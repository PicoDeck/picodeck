// What the SDL shims (sdl_key_hold_shim.c, sdl_pad_axes_shim.c) share: how a
// function of SDL is replaced and how the real one is reached.
//
// Linux (LD_PRELOAD): the shim defines the SDL function itself, and the real
// one is found with dlsym(RTLD_NEXT).
//
// macOS (DYLD_INSERT_LIBRARIES): the dynamic linker binds by library, so a
// function of the same name would not be picked. The shim defines
// shim_<name> and lists the pair in a __DATA,__interpose section, which dyld
// applies to every image but the shim's own, so a call to <name> inside the
// shim reaches SDL's. SHIM_INTERPOSE(name) must follow each definition.
//
//   int SHIM_FN(SDL_PollEvent)(SDL_Event *e) { ... SHIM_REAL(SDL_PollEvent)(e) ... }
//   SHIM_INTERPOSE(SDL_PollEvent)
#ifndef SDL_SHIM_H
#define SDL_SHIM_H

#ifdef __APPLE__
#define SHIM_FN(name) shim_##name
#define SHIM_REAL(name) (name)
#define SHIM_INTERPOSE(name)                                                   \
  __attribute__((used, section("__DATA,__interpose"))) static const struct {   \
    const void *replacement;                                                   \
    const void *replacee;                                                      \
  } shim_interpose_##name = {(const void *)shim_##name, (const void *)name};
#else
#include <dlfcn.h>
#define SHIM_FN(name) name
#define SHIM_REAL(name) ((__typeof__(&name))dlsym(RTLD_NEXT, #name))
#define SHIM_INTERPOSE(name)
#endif

#endif
