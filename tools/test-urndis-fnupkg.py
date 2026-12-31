"""Run from the project root after bmake. Requires QEMU and pexpect."""
import socket
import tempfile
import time

import pexpect


def run(vm, command, expected="", forbidden=None):
    vm.sendline(command)
    vm.expect_exact("# ")
    output = vm.before
    if expected not in output or (forbidden and forbidden in output):
        raise RuntimeError(f"{command}: expected {expected!r}, got {output!r}")


def test(vm, monitor):
    vm.expect_exact("OpenProninx login:")
    vm.sendline("root")
    vm.expect_exact("assword")
    vm.sendline("root")
    vm.expect_exact("# ")
    for action in (None, "device_del phone", "device_add " + device):
        if action:
            monitor.sendall((action + "\n").encode())
            time.sleep(3)
        if action == "device_del phone":
            run(vm, "netinfo", "urndis0: index 1 mtu 1500 link down")
            continue
        run(vm, "netinfo", "gateway 10.0.2.2 leased default")
        run(vm, "ping -c 2 10.0.2.2", "2 packets received")

    run(vm, "fnupkg install greet", "installed greet-")
    run(vm, "fnupkg autoremove --dry-run", forbidden="would remove hello")
    # Simulate an older local package, including a different file payload.
    run(vm, "echo version=0.9 >> /var/db/fnupkg/installed/hello")
    run(vm, "echo previous-payload > /usr/bin/hello")
    run(vm, "fnupkg upgrade hello", "installed hello-1.")
    run(vm, "cat /usr/bin/hello", forbidden="previous-payload")
    run(vm, "fnupkg rollback hello", "installed hello-0.9")
    run(vm, "cat /usr/bin/hello", "previous-payload")
    run(vm, "fnupkg history", "rollback hello 0.9", "upgrade hello 0.9")
    run(vm, "fnupkg remove greet", "removed greet-")
    run(vm, "fnupkg autoremove --dry-run", "would remove hello")
    run(vm, "fnupkg autoremove", "removed hello-0.9")
    run(vm, "fnupkg clean", "cleaned ", "cleaned 0 bytes")
    run(vm, "fnupkg clean", "cleaned 0 bytes")


device = "usb-net,id=phone,netdev=n,bus=xhci.0,mac=52:54:00:12:34:56"
with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX) as monitor:
    path = tmp + "/monitor"
    args = ["-accel", "kvm", "-accel", "tcg", "-m", "1G", "-display", "none",
            "-serial", "stdio", "-monitor", f"unix:{path},server=on,wait=off",
            "-device", "qemu-xhci,id=xhci", "-netdev", "user,id=n",
            "-device", device, "-drive", "file=obj/PRONINX.img,format=raw,snapshot=on"]
    with pexpect.spawn("qemu-system-x86_64", args, encoding="utf8",
                       codec_errors="replace", timeout=90) as vm:
        vm.expect_exact("urndis0:")
        monitor.connect(path)
        test(vm, monitor)
        monitor.sendall(b"quit\n")
        vm.expect(pexpect.EOF)
print("USB RNDIS and fnupkg passed")
