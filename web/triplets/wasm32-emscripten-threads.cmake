include("${CMAKE_CURRENT_LIST_DIR}/wasm32-emscripten.cmake")

# The SDK toolchain and autotools ports don't both consume VCPKG_C_FLAGS.
# Pass the shared-memory flag to emcc itself, including in C++ archives.
set(VCPKG_ENV_PASSTHROUGH EMCC_CFLAGS)
