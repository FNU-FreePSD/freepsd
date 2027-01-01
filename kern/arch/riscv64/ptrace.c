#include "defs.h"
#include "proc.h"
#include "memlayout.h"
#include "ptrace_mach.h"
#include "uvm.h"
#include "rv.h"
#include "board.h"

_Static_assert(sizeof(struct fnu_regs) == __offsetof(struct trapframe, status), "register ABI");
_Static_assert(sizeof(struct savefpu) == sizeof(struct fnu_fpregs), "FP ABI");

void ptrace_set_pc(struct proc *t, uintptr_t pc) { t->tf->pc = pc; }
static int32_t sext(uint32_t value, uint bits) {
  return (int32_t)(value << (32 - bits)) >> (32 - bits);
}

// Compute the actual successor, including compressed RV64C control flow.
static uintptr_t successor(const struct trapframe *tf, uint32_t op) {
  uintptr_t pc = tf->pc;
  const uint64_t *x = tf->x;
  if ((op & 3) != 3) {
    uint kind = op >> 13;
    if ((op & 3) == 1 && kind == 5) { // C.J
      uint off = ((op >> 1) & 0x800) | ((op << 2) & 0x400) |
                 ((op >> 1) & 0x300) | ((op << 1) & 0x80) |
                 ((op >> 1) & 0x40) | ((op << 3) & 0x20) |
                 ((op >> 7) & 0x10) | ((op >> 2) & 0xe);
      return pc + sext(off, 12);
    }
    if ((op & 3) == 1 && kind >= 6) { // C.BEQZ / C.BNEZ
      uint off = ((op >> 4) & 0x100) | ((op << 1) & 0xc0) |
                 ((op << 3) & 0x20) | ((op >> 7) & 0x18) | ((op >> 2) & 6);
      if ((x[8 + ((op >> 7) & 7)] != 0) == (kind == 7))
        return pc + sext(off, 9);
    }
    if ((op & 0xe07f) == 0x8002 && (op & 0xf80)) // C.JR / C.JALR
      return x[(op >> 7) & 31] & ~1UL;
    return pc + 2;
  }
  uint64_t a = x[(op >> 15) & 31], b = x[(op >> 20) & 31];
  switch (op & 127) {
  case 0x6f: // JAL
    return pc + sext(((op >> 11) & 0x100000) | (op & 0xff000) |
                     ((op >> 9) & 0x800) | ((op >> 20) & 0x7fe), 21);
  case 0x67: // JALR
    return (a + sext(op >> 20, 12)) & ~1UL;
  case 0x63: {
    uint cond = (op >> 12) & 7;
    int taken = cond < 2 ? a == b : cond < 6 ? (int64_t)a < (int64_t)b : a < b;
    if (taken != (int)(cond & 1))
      return pc + sext(((op >> 19) & 0x1000) | ((op << 4) & 0x800) |
                       ((op >> 20) & 0x7e0) | ((op >> 7) & 0x1e), 13);
    break;
  }
  }
  return pc + 4;
}

void ptrace_clear(struct proc *t) {
  if (!t->p_p->traced) {
    t->md.db_addr = 0;
    t->md.db_access = t->md.db_hit = 0;
  }
  t->md.step_syscall = 0;
  if (!t->md.step_pc)
    return;
  if (vm_write_force(t, t->md.step_pc, &t->md.step_saved, 2))
    t->killed = 1;
  t->md.step_pc = 0;
  __asm__ volatile("fence.i" ::: "memory");
}

int ptrace_step(struct proc *t, int enable) {
  uint16_t half[2] = {0}, brk = 0x9002; // C.EBREAK
  uintptr_t pc = t->tf->pc;
  pte_t *map = t->p_p->pgdir;
  ptrace_clear(t);
  if (!enable)
    return 0;
  if (t->p_p->ps_nthreads != 1 || !vm_private_text(t, pc))
    return FNU_ERR_UNSUPPORTED;
  if (vm_fault(t, pc, 0) || copyin(map, half, pc, 2))
    return FNU_ERR_FAULT;
  int wide = (half[0] & 3) == 3;
  if (wide && (vm_fault(t, pc + 2, 0) || copyin(map, half + 1, pc + 2, 2)))
    return FNU_ERR_FAULT;
  uint32_t op = half[0] | ((uint32_t)half[1] << 16);
  if (op == 0x73) { // ECALL may replace or fork the address space.
    t->md.step_syscall = 1;
    return 0;
  }
  uintptr_t next = successor(t->tf, op);
  if (next >= USERTOP || next == pc || (wide && next == pc + 2) ||
      !vm_private_text(t, next))
    return FNU_ERR_UNSUPPORTED;
  if (vm_fault(t, next, 0) || copyin(map, &t->md.step_saved, next, 2) ||
      vm_write_force(t, next, &brk, 2))
    return FNU_ERR_FAULT;
  t->md.step_pc = next;
  return 0;
}

// SBI DBTR owns trigger CSRs. Each hart has an independent message area.
struct dbtr_msg { ulong state, control, address, extra; };
static struct dbtr_msg messages[RV_HARTS] __aligned(64);
static ulong installed[RV_HARTS];

static long dbtr(ulong fn, ulong arg, ulong mask) {
  register ulong a0 __asm__("a0") = arg, a1 __asm__("a1") = mask;
  register ulong a6 __asm__("a6") = fn, a7 __asm__("a7") = 0x44425452;
  __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a6), "r"(a7) : "memory");
  return a0 ? (long)a0 : (long)a1;
}

static ulong trigger_type(void) {
  if (dbtr(0, 2UL << 60, 0) > 0)
    return 2UL << 60;
  if (dbtr(0, 6UL << 60, 0) > 0)
    return 6UL << 60;
  return 0;
}

void rv_db_remove(void) {
  ulong *mask = &installed[curcpu() - cpus];
  if (*mask && dbtr(5, 0, *mask) < 0)
    panic("DBTR: trigger removal failed");
  *mask = 0;
}

void rv_db_restore(struct proc *p) {
  if (!p->md.db_access || !p->p_p->traced)
    return;
  int i = curcpu() - cpus;
  struct dbtr_msg *m = &messages[i];
  ulong type = trigger_type();
  if (!type || dbtr(1, V2P(m), 0) < 0)
    goto fail;
  // Exact virtual address, user privilege only, breakpoint exception.
  *m = (struct dbtr_msg){0, type | 8 | p->md.db_access, p->md.db_addr, 0};
  long result = dbtr(3, 1, 0);
  dbtr(1, ~0UL, ~0UL);
  if (result < 0 || m->state >= 64)
    goto fail;
  installed[i] = 1UL << m->state;
  return;
fail:
  p->killed = 1;
}

int rv_db_hit(struct proc *p, uintptr_t addr) {
  if (!p->md.db_access || !installed[curcpu() - cpus])
    return 0;
  if ((p->md.db_access & FNU_DB_EXEC) ? p->tf->pc != p->md.db_addr :
      (addr && addr != p->md.db_addr && addr != p->tf->pc))
    return 0;
  rv_db_remove();
  p->md.db_hit = p->md.db_access;
  p->md.db_access = 0;
  p->p_p->pt_report = FNU_PTRACE_HWBP;
  p->p_p->pt_other = 0;
  return 1;
}

int ptrace_registers(struct proc *me, struct proc *t, int req, uintptr_t address) {
  pte_t *map = me->p_p->pgdir;
  struct fnu_regs regs;
  struct savefpu fp;
  switch (req) {
  case FNU_PT_GETDBREGS: {
    if (!trigger_type())
      return FNU_ERR_UNSUPPORTED;
    struct fnu_dbregs db = {{t->md.db_addr, t->md.db_access, t->md.db_hit}};
    return copyout(map, address, &db, sizeof(db)) ? FNU_ERR_FAULT : 0;
  }
  case FNU_PT_SETDBREGS: {
    struct fnu_dbregs db;
    if (!trigger_type())
      return FNU_ERR_UNSUPPORTED;
    if (copyin(map, &db, address, sizeof(db)))
      return FNU_ERR_FAULT;
    if (db.dr[0] >= USERTOP || db.dr[1] > FNU_DB_EXEC ||
        (db.dr[1] == FNU_DB_EXEC && (db.dr[0] & 1)))
      return FNU_ERR_INVALID;
    t->md.db_addr = db.dr[0];
    t->md.db_access = db.dr[1];
    t->md.db_hit = 0;
    return 0;
  }
  case FNU_PT_GETREGS:
    memcpy(&regs, t->tf, sizeof(regs));
    regs.x[0] = 0;
    return copyout(map, address, &regs, sizeof(regs)) ? FNU_ERR_FAULT : 0;
  case FNU_PT_SETREGS:
    if (copyin(map, &regs, address, sizeof(regs)))
      return FNU_ERR_FAULT;
    if (regs.pc >= USERTOP || (regs.pc & 1) || regs.x[2] > USERTOP)
      return FNU_ERR_INVALID;
    regs.x[0] = 0;
    memcpy(t->tf, &regs, sizeof(regs));
    return 0;
  case FNU_PT_GETFPREGS:
    fp = t->md.fpu;
    fp.pad = 0;
    return copyout(map, address, &fp, sizeof(fp)) ? FNU_ERR_FAULT : 0;
  case FNU_PT_SETFPREGS:
    if (copyin(map, &fp, address, sizeof(fp)))
      return FNU_ERR_FAULT;
    if (fp.fcsr & ~255U)
      return FNU_ERR_INVALID;
    fp.pad = 0;
    t->md.fpu = fp;
    return 0;
  default:
    return FNU_ERR_UNSUPPORTED;
  }
}
