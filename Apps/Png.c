// Only the pixel-capable CLI needs a PNG writer. The legacy host gets it from raylib.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
