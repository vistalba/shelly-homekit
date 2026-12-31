cmake_minimum_required(VERSION 3.24)
set(PYTHON_DEPS_CHECKED 1)  # Save some build time
set(EXTRA_CFLAGS $ENV{EXTRA_CFLAGS})
set(EXTRA_CPPFLAGS $ENV{EXTRA_CPPFLAGS})
set(EXTRA_CXXFLAGS $ENV{EXTRA_CXXFLAGS})

# Add binary libs.
separate_arguments(app_bin_libs NATIVE_COMMAND "$ENV{APP_BIN_LIBS}")
foreach(bin_lib ${app_bin_libs})
  get_filename_component(target_name ${bin_lib} NAME_WLE)
  add_prebuilt_library(${target_name} ${bin_lib})
  target_link_libraries(${CMAKE_PROJECT_NAME}.elf PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,${target_name}>")
endforeach()

# To store information about crashes, see esp32xx_reset_info.c.
target_link_options(${CMAKE_PROJECT_NAME}.elf PRIVATE "-Wl,--wrap=esp_panic_handler")
