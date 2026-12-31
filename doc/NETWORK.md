# Networking

The stack is lwIP 2.2.1 under `kern/net/lwip/`, the interface layer in
`kern/net/if.c` and the drivers below it. DNS and ping live in userspace.

## Drivers

### Android USB tethering (`urndis0`)

Connect the phone with a data cable and enable USB tethering. The OpenBSD
urndis port supports RNDIS devices. Phones exposing only CDC-NCM need a
different driver. Run `netinfo` to check the link, DHCP lease and default
route. Ping the reported gateway, then try `resolve google.com` to check DNS.
Reconnecting a device with the same MAC reuses its interface. A changed
MAC consumes another interface slot until reboot.

To test with QEMU's USB network adapter as the only NIC, run

```sh
bmake qemu-live QEMU_NET_OPTS='-device qemu-xhci,id=xhci -netdev user,id=n -device usb-net,netdev=n,bus=xhci.0'
```

After building the live image, `python3 tools/test-urndis-fnupkg.py`
tests DHCP, ping, USB reconnection and package management in a disposable
QEMU snapshot. It requires Python pexpect and the default live login.

### Intel 10 Gigabit Ethernet (`ix0`, experimental)

The OpenBSD ix port uses a single RX/TX queue pair, MSI or INTx and MTU
1500. Only these Intel (8086) PCI functions are matched.

| Controller | PCI device IDs |
| --- | --- |
| 82599 SFP+ (including X520) | 10fb, 1507, 154d |
| X540-T2 / T1 | 1528, 1560 |
| X550-T2 / T1 | 1563, 15d1 |

Install a supported SFP+ module or DAC before boot. This port does not
implement module hotplug, SR-IOV virtual functions, jumbo frames, RSS or
checksum offload. Check `dmesg` for EEPROM and link setup errors. Use
`netinfo ix0` to see link speed, DHCP and counters. Each PCI function
gets a separate interface. The first active interface may already own the
default route, so test with other network cables disconnected.

The host test in `tools/test-ix.c` checks PCI dispatch, shared MAC operations,
descriptor reuse and drop handling. Build instructions are in its header.
It uses simulated register storage. Hardware DMA, PHY negotiation and IRQ
delivery require verification on a physical NIC.

### VMware VMXNET3 (`vmx0`)

The port uses revision 1, one queue pair, MTU 1500 and a single interrupt
vector. To test it as the only network adapter, run

```sh
bmake qemu-live QEMU_NET_OPTS='-netdev user,id=n -device vmxnet3,netdev=n'
```

After building the image, `python3 tools/test-vmx.py` checks DHCP, 520 ICMP
replies and link recovery in a QEMU snapshot. It requires Python pexpect.
The QEMU test does not exercise VMware ESXi.

### Intel PRO/1000 (`em0`)

`kern/net/e1000.c` sits on Intel's shared code in `third_party/e1000/`,
taken from FreeBSD as is. It knows the same 189 device ids as FreeBSD's `em`
and `igb`: the 8254x, 82571 to 82583, the ICH and PCH parts up to Meteor Lake,
and the 82575, 82576, 82580, I350, I210 and I211. The T520's 82579LM works.
QEMU's `e1000`, `e1000e` and `igb` all attach.

### Realtek (`re0`)

`kern/net/re.c` is written after OpenBSD's `re.c`. It handles the RTL8139C+,
RTL8101 to 8106, RTL8168B to 8168H, RTL8169 and RTL8401 to 8411. It was
written for the RTL8168 in the Y520. QEMU's `rtl8139` uses the 8139C+ path.

### VirtIO (`vtnet0`)

Legacy VirtIO PCI (`0x1af4:0x1000`). QEMU: `-device virtio-net-pci`.

## lwIP glue

`kern/net/lwip/lwip.c` connects lwIP to the kernel. With `NO_SYS`, the
spinlock `netlock` protects shared protocol state and timers. UDP senders
allocate and fill private packets before taking it. A single-use UDP packet
can pass through loopback to the receiver without a second payload copy.
Each datagram socket protects its own receive queue. Borrowed, shared or
chained input is copied, and a peek keeps a reference until the reader
finishes.

Each TCP connection has a receive ring. The window shrinks when the reader
stops reading. Buffers start at `net.inet.tcp.recvspace` (64 KB) and
`net.inet.tcp.sendspace` (32 KB) and grow up to 2 MB with window scaling,
like FreeBSD's autotuning. `sendbuf_auto` and `recvbuf_auto` turn that off.

RTT is measured per segment in nanoseconds, since lwIP's 500 ms ticks are
too coarse for a LAN. Initial sequence numbers follow RFC 6528 (SipHash over
the 4-tuple). `close(2)` sends FIN. `shutdown(SHUT_RD)` stays local because
lwIP would answer later data with RST.

Do not define `LWIP_DEBUG` at all; lwIP tests it with `#ifdef`.

## Sockets

`kern/socket.c` provides the BSD socket calls. A socket is a file descriptor,
so `read`, `write`, `close`, `dup`, `fcntl` and `select` work on it. Numbers
and structures are in `doc/ABI.md`.

Raw ICMP and ICMPv6 sockets (`SOCK_RAW` with `IPPROTO_ICMP` or
`IPPROTO_ICMPV6`) deliver datagrams with the IP header. lwIP computes the
outgoing ICMPv6 checksum after selecting the source address. Only root can open one. `ping` is setuid root and drops
privileges after opening it.

## IPv6

IPv6 is on in the same lwIP build as IPv4 (`LWIP_IPV6`, `LWIP_IPV6_ND`,
`LWIP_IPV6_AUTOCONFIG` in `kern/net/lwip/port/include/lwipopts.h`). Every
interface makes a link-local address from its MAC address at attach, and a
global address comes from the router advertisements of a network that sends
them, so no configuration is needed. QEMU's user-mode network advertises
`fec0::/64`. Neighbor Discovery, duplicate address detection and MLD are in
use; the e1000 driver takes all multicast frames so that this traffic arrives.

`netinfo` prints both addresses. An `AF_INET6` socket is an IPv6 socket; it
does not also take IPv4. A link-local address needs a scope, which is the
interface index, in `sin6_scope_id`. `inet_pton` and `inet_ntop` handle both
families. `::1` is the loopback address, on lwIP's own loopback interface.

The stateless DHCPv6 client requests DNS information when a router
advertises other configuration. Router advertisements can also supply
recursive DNS servers directly (RDNSS). Address assignment uses SLAAC.
Stateful DHCPv6 leases are unsupported.

Root can set one static unicast address per interface at runtime. The
prefix length may be 0 through 128. The gateway must be link-local or
within the configured prefix. The interface supplies the scope for a
link-local gateway or DNS server. Omit the gateway for an on-link network
or use `-` to specify DNS without a gateway.

```sh
netconfig em0 inet6 2001:db8:1::20/64 fe80::1 2001:db8:1::53
netinfo em0
netconfig em0 inet6 auto
```

Static mode retains the link-local address and disables router advertisement
processing on that interface. `netinfo` reports `tentative` while duplicate
address detection runs, then `static` or `duplicate`. Switching back to
`auto` restarts router solicitation. Allow time for SLAAC and duplicate
address detection before using the new address. IPv4 configuration is independent.

Use `-6` for names with `resolve`, `ping`, `netecho` and the SSH client.
The last three also recognize IPv6 literals without a flag. For a link-local
peer append `%` and the interface index printed by `netinfo`. For example,
on interface 1 a peer might be reachable with `ping -c 3 fe80::2%1`.

To check TCP on one machine, run `netecho -6 7000` in one shell and
`netecho -6 7000 localhost hello` in another. Add `-u` on both sides for UDP.

## Names

IPv4 DNS servers come from DHCP or `netconfig` and appear in
`net.inet.dns.servers`. IPv6 servers appear in `net.inet6.dns.servers`.
`netinfo` prints both lists when present.

In libfnu, `fnu_resolve()` and `fnu_resolve6()` try numeric addresses,
then matching entries in `/etc/hosts`, then A or AAAA queries respectively.
Both can query servers over IPv4 or IPv6 UDP. `fnu_resolve6()` writes
16 address bytes and a numeric scope ID (zero for unscoped addresses).
Programs using BSD sockets can use `fnu_sockaddr_init()` in `<fnu/net.h>`.

## Tools

| command | what it does |
| :--- | :--- |
| `netinfo` | interfaces, addresses, gateway, DNS, DHCP state, counters |
| `netconfig` | IPv4 or IPv6 configuration |
| `netstat [-46alntu]` | numeric TCP and UDP endpoints and states |
| `netstat [-46n] neighbors` | ARP and IPv6 neighbor cache, also available with `-N` |
| `ping [-6] [-c count] [-i wait] host` | ICMP echo |
| `resolve [-6] name ...` | look up names |
| `netecho [-6] [-u] port [host message]` | TCP or UDP echo server, or send a message to one |
| `ssh [-6] [-p port] [-i key] [-l user] [-t] [-T] [user@]host [command]` | SSH client |
| `sftp [-6] [-P port] [-i key] [user@]host` | SFTP version 3 client |
| `sshd [-p port] [-d]` | SSH server, started by the supervisor |
| `ssh-keygen [-t ed25519] [-f file] [-C comment] [-l]` | make or fingerprint a key |

Use `-4` or `-6` to select an address family, `-t` or `-u` to select
TCP or UDP and `-l` for listeners and bound UDP sockets. The default
includes all states. `-a` selects all states and `-n` selects numeric
output, which is already the default. Neighbor entries show interface,
address, link-layer address, reachability and router status.

For IPv4, `INCOMPLETE` means ARP is waiting for a reply and the link address
is unknown. `REACHABLE` means a cached mapping is within its normal lifetime.
`STALE` means its next use will trigger a refresh, and `PROBE` means lwIP
has sent a refresh request. These states describe the ARP cache. IPv6 uses
Neighbor Discovery's own state machine, including `DELAY`.

## SSH

`user/ssh/` speaks SSH-2 with `curve25519-sha256`, `ssh-ed25519` and
`chacha20-poly1305@openssh.com`, plus `kex-strict`. The crypto is OpenBSD's.
It talks to OpenSSH 10. Host keys go to `~/.ssh/known_hosts`,
`~/.ssh/id_ed25519` is tried before a password, and `sshd` reads
`~/.ssh/authorized_keys`. The host key is created on first start. The server listens on IPv4. There is
no agent forwarding or `scp`.

## SFTP

The SSH server accepts the `sftp` subsystem on a session without a PTY.
It runs under the authenticated account, starting in its home directory
with the same filesystem permissions as a shell session. It supports
SFTP version 3, including file and directory operations, attributes,
symbolic links and the OpenSSH `posix-rename` and `fsync` extensions.

The FNU client uses `ssh -s` for transport and shares the SSH host key
and authentication settings. It accepts commands interactively or on
standard input. Paths with spaces can be quoted.

```text
sftp user@host
sftp> pwd
sftp> ls
sftp> put local.txt remote.txt
sftp> get remote.txt copy.txt
sftp> quit
```

Other commands include `cd`, `mkdir`, `rmdir`, `rm`, `rename` and `help`.
Transfers operate on individual files. A failed transfer can leave a
partial destination file.
