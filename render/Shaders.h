#pragma once
#include <GLES3/gl3.h>

namespace tabcad {
// Compiles and links a program; 0 when that failed. The last two come before the text of each shader.
GLuint buildProgram(const char* vertex, const char* fragment, const char* beforeVertex = "", const char* beforeFragment = "");
} // namespace tabcad
