# Include from an app's Makefile to build against the host gfx3d (see gfx3d_host.h):
#
#   PICODECK = /path/to/picodeck
#   include $(PICODECK)/sdk/host/gfx3d_host.mk
#   my_tool: my_tool.o $(GFX3D_HOST_OBJS)
#
# The firmware's sources compile with their own include path (their os.h is the firmware's),
# into $(GFX3D_HOST_BUILD), so they never mix with the app's include path.
GFX3D_HOST_BUILD  ?= build/gfx3d_host
GFX3D_HOST_CC     ?= $(or $(HOSTCC),cc)
GFX3D_HOST_SRCS    = $(PICODECK)/src/os/gfx3d.c $(PICODECK)/src/os/gfx3d_api.c \
                     $(PICODECK)/sdk/host/gfx3d_host.c
GFX3D_HOST_CFLAGS  = -std=gnu11 -O2 -g -ffp-contract=off -DGFX3D_MALLOC=malloc -DGFX3D_FREE=free \
                     -I$(PICODECK)/sdk/host -I$(PICODECK)/src/os -I$(PICODECK)/src/drivers
GFX3D_HOST_OBJS    = $(addprefix $(GFX3D_HOST_BUILD)/,gfx3d.o gfx3d_api.o gfx3d_host.o)
# What an app's own files need to include gfx3d_host.h next to the SDK's os.h.
GFX3D_HOST_INCLUDE = -I$(PICODECK)/sdk/host

$(GFX3D_HOST_BUILD)/gfx3d.o: $(PICODECK)/src/os/gfx3d.c
	@mkdir -p $(GFX3D_HOST_BUILD)
	$(GFX3D_HOST_CC) $(GFX3D_HOST_CFLAGS) -c $< -o $@
$(GFX3D_HOST_BUILD)/gfx3d_api.o: $(PICODECK)/src/os/gfx3d_api.c
	@mkdir -p $(GFX3D_HOST_BUILD)
	$(GFX3D_HOST_CC) $(GFX3D_HOST_CFLAGS) -c $< -o $@
$(GFX3D_HOST_BUILD)/gfx3d_host.o: $(PICODECK)/sdk/host/gfx3d_host.c
	@mkdir -p $(GFX3D_HOST_BUILD)
	$(GFX3D_HOST_CC) $(GFX3D_HOST_CFLAGS) -c $< -o $@
