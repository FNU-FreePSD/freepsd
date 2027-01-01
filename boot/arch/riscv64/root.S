.section .data.root,"a"
.balign 512
.globl root_start, root_end
root_start:
#ifdef ROOT_IMAGE
.incbin ROOT_IMAGE
#endif
root_end:
#ifdef RV_INSTALLER
.globl rv_installer
rv_installer:
.byte 1
#endif
