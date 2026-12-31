#include <machine/uaccess.h>
#include <machine/pte.h>

char *uva_kva(pte_t *pgdir, char *uva) {
  pte_t *pte;

  if ((uintptr_t)uva >= USERTOP)
    return 0;
  pte = hat_pte(pgdir, uva, 0);
  if (pte == 0 || !pte_present(*pte)) {
    if (!may_fault() || vm_fault_pgdir(pgdir, (uintptr_t)uva, 0) != 0)
      return 0;
    pte = hat_pte(pgdir, uva, 0);
    if (pte == 0 || !pte_present(*pte))
      return 0;
  }
  if (!pte_user(*pte))
    return 0;
  return (char *)pte_page(*pte);
}

// the same for a write
static char *uva_kva_write(pte_t *pgdir, char *uva) {
  pte_t *pte;

  pte = hat_pte(pgdir, uva, 0);
  if (pte == 0 || !pte_present(*pte) || pte_cached(*pte) ||
      !pte_writable(*pte)) {
    if (!may_fault() || vm_fault_pgdir(pgdir, (uintptr_t)uva, 1) != 0)
      return 0;
    pte = hat_pte(pgdir, uva, 0);
    if (pte == 0 || !pte_present(*pte) || !pte_writable(*pte))
      return 0;
  }
  return uva_kva(pgdir, uva);
}

int uva_prefault(pte_t *pgdir, uintptr_t va, int write) {
  char *ka = write ? uva_kva_write(pgdir, (char *)va) : uva_kva(pgdir, (char *)va);

  return ka != 0 ? 0 : -1;
}

int uva_range_ok(pte_t *pgdir, uintptr_t va, size_t len) {
  uintptr_t a;

  if (len == 0)
    return 0;
  if (va >= USERTOP || len > USERTOP - va)
    return -1;
  for (a = PGROUNDDOWN(va); a < va + len; a += PGSIZE)
    if (uva_kva(pgdir, (char *)a) == 0)
      return -1;
  return 0;
}

int copyout(pte_t *pgdir, uintptr_t va, void *p, size_t len) {
  char *src = (char *)p, *page;
  size_t chunk;
  uintptr_t pg;

#if UACCESS_DIRECT
  if (own_space(pgdir, va, len))
    return copy_user((void *)va, p, len, &curproc->pcb_onfault) == 0 ? 0 : -1;
#endif
  while (len > 0) {
    pg = (uintptr_t)PGROUNDDOWN(va);
    page = uva_kva_write(pgdir, (char *)pg);
    if (page == 0)
      return -1;
    chunk = PGSIZE - (va - pg);
    if (chunk > len)
      chunk = len;
    memmove(page + (va - pg), src, chunk);
    len -= chunk;
    src += chunk;
    va = pg + PGSIZE;
  }
  return 0;
}

int copyin(pte_t *pgdir, void *p, uintptr_t va, size_t len) {
  char *dst = (char *)p, *page;
  size_t chunk;
  uintptr_t pg;

#if UACCESS_DIRECT
  if (own_space(pgdir, va, len))
    return copy_user(p, (void *)va, len, &curproc->pcb_onfault) == 0 ? 0 : -1;
#endif
  while (len > 0) {
    pg = (uintptr_t)PGROUNDDOWN(va);
    page = uva_kva(pgdir, (char *)pg);
    if (page == 0)
      return -1;
    chunk = PGSIZE - (va - pg);
    if (chunk > len)
      chunk = len;
    memmove(dst, page + (va - pg), chunk);
    len -= chunk;
    dst += chunk;
    va = pg + PGSIZE;
  }
  return 0;
}

int copyinstr(pte_t *pgdir, char *buf, uintptr_t va, size_t len, size_t *done) {
  size_t got = 0, off;
  uintptr_t pg;
  char *page;

#if UACCESS_DIRECT
  if (own_space(pgdir, va, 1))
    return copy_user_str(buf, (const char *)va,
                         len < USERTOP - va ? len : USERTOP - va, done,
                         &curproc->pcb_onfault);
#endif

  while (got < len) {
    pg = (uintptr_t)PGROUNDDOWN(va);
    if ((page = uva_kva(pgdir, (char *)pg)) == 0)
      return FNU_ERR_FAULT;
    for (off = va - pg; off < PGSIZE && got < len; off++, va++)
      if ((buf[got++] = page[off]) == 0) {
        if (done != 0)
          *done = got;
        return 0;
      }
  }
  return FNU_ERR_NAMETOOLONG;
}
