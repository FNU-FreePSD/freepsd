.section .data.root,"a"
.balign 512
.globl root_start, root_end
root_start:
#ifdef ROOT_IMAGE
.incbin ROOT_IMAGE
#endif
root_end:
