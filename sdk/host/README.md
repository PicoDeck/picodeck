# sdk/host: the native API's gfx3d on the host

For a native app's own host tests and tools: the exact table the app gets as `api->gfx3d` on the
device (`src/os/gfx3d_api.c` over `src/os/gfx3d.c`), drawing into a 320 x 320 buffer you own.
Every frame you check then goes through the real renderer, so counts (`getStats`) and pixels
match the device. Timing does not: judge speed on the device.

```make
PICODECK = /path/to/picodeck
include $(PICODECK)/sdk/host/gfx3d_host.mk

build/check: tools/check.c src/render.c $(GFX3D_HOST_OBJS)
	cc -Isrc -Isdk/native $(GFX3D_HOST_INCLUDE) $^ -lm -o $@
```

```c
#include "gfx3d_host.h"
static uint16_t fb[320 * 320];
gfx3d_host_target(fb, 320, 320);              // where end() draws
const picocalc_gfx3d_t *g3 = gfx3d_host_api();  // pass it where your app passes api->gfx3d
```

`gfx3d_host_clip` sets the clip rect, as `display->setClipRect` does on the device. Pixels are
host-order RGB565, not the device back buffer's byte-swapped order. `tests/unit/test_gfx3d_host.c`
is a worked example.
