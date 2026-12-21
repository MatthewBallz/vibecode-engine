// Compile third party implementations once, separately from the fast edit/build loop.
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
