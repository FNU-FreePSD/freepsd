"""Test VMXNET3 in a disposable QEMU live image after bmake. Requires pexpect."""
import socket
import tempfile
import time

import pexpect


def check(vm, command, expected, retry_seconds=0):
    deadline = time.monotonic() + retry_seconds
    while True:
        vm.sendline(command)
        vm.expect_exact("# ")
        if expected in vm.before:
            return
        if time.monotonic() >= deadline:
            raise RuntimeError(f"{command} expected {expected!r}, got {vm.before[-600:]!r}")
        time.sleep(0.5)


with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX) as monitor:
    path = tmp + "/monitor"
    args = ["-accel", "kvm", "-accel", "tcg", "-m", "1G", "-display", "none",
            "-serial", "stdio", "-monitor", f"unix:{path},server=on,wait=off",
            "-netdev", "user,id=n", "-device", "vmxnet3,id=nic,netdev=n",
            "-drive", "file=obj/PRONINX.img,format=raw,snapshot=on"]
    with pexpect.spawn("qemu-system-x86_64", args, encoding="utf8",
                       codec_errors="replace", timeout=90) as vm:
        vm.expect_exact("OpenProninx login:")
        if "vmx0: address" not in vm.before:
            raise RuntimeError(vm.before[-1800:])
        monitor.connect(path)
        vm.sendline("root")
        vm.expect_exact("assword")
        vm.sendline("root")
        vm.expect_exact("# ")
        check(vm, "netinfo vmx0", "gateway 10.0.2.2 leased default", 15)
        # Cross the end of the command and completion rings twice.
        check(vm, "ping -i 0.01 -c 520 10.0.2.2", "520 packets received")
        for state in ("off", "on"):
            monitor.sendall(f"set_link nic {state}\n".encode())
            check(vm, "netinfo vmx0", "link down" if state == "off" else "link up", 10)
        check(vm, "netinfo vmx0", "gateway 10.0.2.2 leased default", 15)
        check(vm, "ping -c 2 10.0.2.2", "2 packets received")
        monitor.sendall(b"quit\n")
        vm.expect(pexpect.EOF)
print("VMXNET3 DHCP, ring wraparound and link recovery passed")
