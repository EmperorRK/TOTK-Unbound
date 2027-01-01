// The body of AMD's Vulkan Memory Allocator (MIT). Its header vk_mem_alloc.h, which the build brings along, holds both a C
// interface, which the renderer uses, and the C++ code behind it, which has to be compiled in exactly one place: here.
#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 1
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <vulkan/vulkan.h>
#include "vk_mem_alloc.h"
