"""Exercise native hibernation and guided installation on disposable disks."""
import argparse
from pathlib import Path
import tempfile

import pexpect


def boot(kernel, ram):
    args = ["-machine", options.machine, "-bios", options.bios, "-m", ram, "-smp", str(options.cpus),
            "-nographic", "-no-reboot", "-netdev", "user,id=nic",
            "-device", "virtio-gpu-device", "-device", "virtio-keyboard-device",
            "-device", "virtio-mouse-device",
            "-global", "virtio-mmio.force-legacy=false",
            "-device", "virtio-blk-device,drive=rootfs"]
    nic = options.nic + ",netdev=nic"
    if options.bridge:
        args += ["-device", "pcie-pci-bridge,id=bridge"]
        nic += ",bus=bridge,addr=1"
    args += ["-device", nic]
    if options.xhci:
        args += ["-device", "qemu-xhci"]
    if kernel:
        args += ["-kernel", str(kernel)]
    else:
        args += ["-drive", "if=pflash,unit=0,format=raw,readonly=on,file=" +
                 options.flash.replace(",", ",,")]
    vm = pexpect.spawn("sh", [str(Path(__file__).with_name("run-riscv64-disk.sh")),
                              options.seed, str(disk), options.qemu, *args],
                       encoding="utf8", codec_errors="replace", timeout=180)
    if options.verbose:
        import sys
        vm.logfile_read = sys.stdout
    return vm


def login(vm, password):
    vm.expect_exact("login:")
    vm.sendline("root")
    vm.expect_exact("Password:")
    vm.sendline(password)
    vm.expect_exact("# ")


def shutdown(vm):
    vm.sendline("poweroff")
    vm.expect_exact("Powering system off")
    vm.expect(pexpect.EOF)


def install():
    with disk.open("xb") as target:
        target.truncate(options.size << 20)
    password = "test-install"
    with boot(options.installer, "768M") as vm:
        for prompt, answer in [
            ("Start installation", ""), ("Easy install", ""),
            ("Select the whole disk", ""), ("Hostname for this computer", "rvtest"),
            ("Choose a password", password), ("Enter the same password", password),
            ("All data on", "\x1b[B"), ("Installation complete", "\x1b[B")
        ]:
            vm.expect_exact(prompt)
            vm.send(answer + "\r")
        vm.expect(pexpect.EOF)
    with boot(None, "384M") as vm:
        vm.expect_exact("Booting fnu-boot from disk")
        login(vm, password)
        vm.sendline("echo name-$(hostname)")
        vm.expect_exact("name-rvtest")
        vm.expect_exact("# ")
        vm.sendline("token=disk; hibernate; echo session-$token")
        vm.expect_exact("100% written")
        vm.expect(pexpect.EOF)
    with boot(None, "384M") as vm:
        vm.expect_exact("Booting fnu-boot from disk")
        vm.expect_exact("restored RISC-V context")
        vm.expect_exact("session-disk")
        shutdown(vm)
    print("RISC-V installation and disk login passed")


def hibernate():
    with boot(options.kernel, "384M") as vm:
        if options.bridge:
            vm.expect_exact("at pci 1:1.0")
        if options.nic == "vmxnet3" and "aia=aplic-imsic" in options.machine:
            vm.expect_exact("msi, vector")
        if options.xhci:
            vm.expect_exact("msi-x, vector")
        login(vm, "root")
        if options.dbtr:
            vm.sendline("/usr/tests/exectest")
            if vm.expect_exact(["SBI hardware store trigger", "firmware has no debug triggers"]):
                raise RuntimeError("DBTR requires firmware with debug triggers")
            vm.expect_exact("SBI hardware load trigger")
            vm.expect_exact("SBI hardware execution trigger")
            vm.expect_exact("exectest: ok")
            vm.expect_exact("# ")
        vm.sendline("trace -s 64 /usr/bin/true")
        vm.expect_exact("63: pc ")
        vm.expect_exact("exited with status 0")
        vm.expect_exact("# ")
        vm.sendline("token=alive; hibernate; echo session-$token")
        vm.expect_exact("100% written")
        vm.expect(pexpect.EOF)
    with boot(options.kernel, "384M") as vm:
        vm.expect_exact("restored RISC-V context")
        vm.expect_exact("session-alive")
        vm.expect_exact("# ")
        vm.sendline("test -r /etc/myname && echo disk-ok")
        vm.expect_exact("\ndisk-ok")
        vm.expect_exact("# ")
        # A physical link can renegotiate after the driver restarts.
        for _ in range(10):
            vm.sendline("ping -c 2 10.0.2.2")
            vm.expect_exact("# ")
            if "2 packets received" in vm.before:
                break
            vm.sendline("sleep 1")
            vm.expect_exact("# ")
        else:
            raise RuntimeError("no connectivity after resume")
        shutdown(vm)
    print("RISC-V native hibernation passed")


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("seed")
parser.add_argument("kernel")
parser.add_argument("--machine", default="virt")
parser.add_argument("--bios", default="default")
parser.add_argument("--nic", default="virtio-net-device")
parser.add_argument("--bridge", action="store_true")
parser.add_argument("--xhci", action="store_true")
parser.add_argument("--dbtr", action="store_true")
parser.add_argument("--flash")
parser.add_argument("--installer", help="test installation instead of hibernation")
parser.add_argument("--qemu", default="qemu-system-riscv64")
parser.add_argument("--cpus", type=int, default=1)
parser.add_argument("--size", type=int, default=192, help="installer destination in MiB")
parser.add_argument("--verbose", action="store_true")
options = parser.parse_args()
if options.installer and not options.flash:
    parser.error("--installer requires --flash")
with tempfile.TemporaryDirectory() as work:
    disk = Path(work) / "target.img"
    if options.installer:
        install()
    else:
        hibernate()
