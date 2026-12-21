#ifndef CHARM_WIRELESS
.section .rodata.charm,"a",@progbits
.balign 4
.ascii "DotCharm/Locale:"
.global charm_default_language
charm_default_language:
#ifdef CHARM_INSTALLER
// English unless the USB installer supplies a supported language.
.long 1
#else
// Preserve the historical default for standalone builds.
.long 0
#endif
.ascii "DotCharm/Atlas1:"
.global charm_atlas_bytes
charm_atlas_bytes:
.long .Latlas_end - charm_atlas
.global charm_atlas
charm_atlas:
#ifndef CHARM_INSTALLER
.incbin ".runtime/atlas.bin"
#endif
.Latlas_end:
#ifdef CHARM_INSTALLER
// Reserve a blank slot. The Mac copies only the connected watch's own artwork.
.space 1038336
#endif

// Filled only in the private USB installer's copy.
.balign 4
.ascii "DotCharm/Pair1:"
.global charm_pair
charm_pair:
.space 2816
#else
#include "watch_build.h"
.section .rodata.charm,"a",@progbits
.balign 4
.global charm_wireless_stamp
charm_wireless_stamp:
.ascii "DotCharm/S3OTA1:"
.long CHARM_WATCH_BUILD
#endif
