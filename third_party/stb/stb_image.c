/* The single translation unit that compiles stb_image's implementation
   (carcosa ADR-0014). Every other file includes stb_image.h for the declarations only.

   CMakeLists.txt defines two options for this file and for every file that
   includes the header (so both see the same functions):
   STBI_ONLY_PNG: only the PNG decoder is compiled (smaller, and less code that
   reads untrusted bytes). STBI_NO_STDIO: no functions that open files by name;
   The engine reads files itself (core::read_file, which handles UTF-8 paths) and
   decodes them from memory. */
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
