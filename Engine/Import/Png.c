// A PNG writer of its own: other programs of this repository bring theirs with the same names.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

int haniyaWritePng(void (*write)(void* to, void* data, int size), void* to, int width, int height, const void* rgba) {
    return stbi_write_png_to_func(write, to, width, height, 4, rgba, width * 4);
}
