.section .rodata.charm,"a",@progbits
.balign 4
.global charm_atlas
charm_atlas:
.incbin ".runtime/atlas.bin"
