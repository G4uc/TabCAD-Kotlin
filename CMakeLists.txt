cmake_minimum_required(VERSION 3.22)
project(TabCAD VERSION 0.0.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(ANDROID)
  # One folder per ABI, made by scripts/build-occt-android.sh
  set(TABCAD_OCCT_ROOT "" CACHE PATH "Folder with the static OpenCASCADE builds")
  set(OCCT_INCLUDE_DIR ${TABCAD_OCCT_ROOT}/${ANDROID_ABI}/include/opencascade)
  link_directories(${TABCAD_OCCT_ROOT}/${ANDROID_ABI}/lib)
  add_compile_options(-ffunction-sections -fdata-sections -fvisibility=hidden)
  add_link_options(-Wl,--gc-sections -Wl,-z,max-page-size=16384)
else()
  find_path(OCCT_INCLUDE_DIR Standard.hxx PATH_SUFFIXES opencascade REQUIRED)
endif()

add_library(tabcad_core STATIC
  core/kernel/Fillet.cpp core/kernel/ShapeIO.cpp core/kernel/TestPart.cpp core/document/Document.cpp core/document/Assemble.cpp core/document/FileFormats.cpp core/document/Export.cpp core/document/MeshFiles.cpp core/document/MeshBody.cpp
  core/params/Expression.cpp core/sketch/Solver.cpp core/sketch/Sketch.cpp core/sketch/Bent.cpp core/sketch/Offset.cpp core/sketch/Svg.cpp core/sketch/Trace.cpp core/sketch/Regions.cpp core/sketch/Freehand.cpp core/sketch/Text.cpp core/sketch/InkShapes.cpp core/sketch/Editor.cpp
  core/model/Body.cpp core/model/Picture.cpp core/model/Operations.cpp core/model/Assembly.cpp core/model/Joints.cpp core/model/Shell.cpp core/model/Taper.cpp core/model/Thread.cpp core/model/Measure.cpp core/model/Model.cpp core/drawing/Drawing.cpp core/drawing/Projector.cpp
  render/Paint.cpp render/Mesh.cpp render/Studio.cpp render/SceneRenderer.cpp render/View.cpp)
target_compile_options(tabcad_core PRIVATE -Wall -Wextra)
target_include_directories(tabcad_core PUBLIC ${CMAKE_SOURCE_DIR})
target_include_directories(tabcad_core SYSTEM PUBLIC ${OCCT_INCLUDE_DIR})
if(ANDROID)
  set(TABCAD_GL GLESv3)
else()
  set(TABCAD_GL GLESv2 EGL)
endif()
target_link_libraries(tabcad_core PUBLIC
  -Wl,--start-group TKHLR TKOffset TKFillet TKBool TKBO TKPrim TKMesh TKShHealing TKTopAlgo TKGeomAlgo TKBRep TKGeomBase TKG3d TKG2d TKMath TKernel -Wl,--end-group
  ${TABCAD_GL} z)

if(ANDROID)
  add_library(tabcad SHARED app/src/main/cpp/jni.cpp)
  target_link_libraries(tabcad PRIVATE tabcad_core EGL jnigraphics log)
  target_link_options(tabcad PRIVATE -Wl,--exclude-libs,ALL)
elseif(EXISTS ${CMAKE_SOURCE_DIR}/tests/CMakeLists.txt) # tests are kept out of the public repository
  enable_testing()
  add_subdirectory(tests)
endif()
