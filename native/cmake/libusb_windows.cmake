# libusb for Windows (MinGW), built from third_party/libusb as a static library, plus a pkg-config file so devourer's
# pkg_check_modules(libusb-1.0) finds its headers (as libusb_android.cmake does).
set(_lu ${FPVDROID_ROOT}/third_party/libusb)
set(_cfg ${CMAKE_BINARY_DIR}/libusb-config)
file(WRITE ${_cfg}/config.h
"#define PLATFORM_WINDOWS 1\n#define ENABLE_LOGGING 1\n#define DEFAULT_VISIBILITY\n#define PRINTF_FORMAT(a, b)\n#define HAVE_STRUCT_TIMESPEC 1\n")
add_library(usb-1.0-static STATIC
  ${_lu}/libusb/core.c ${_lu}/libusb/descriptor.c ${_lu}/libusb/hotplug.c ${_lu}/libusb/io.c
  ${_lu}/libusb/strerror.c ${_lu}/libusb/sync.c
  ${_lu}/libusb/os/events_windows.c ${_lu}/libusb/os/threads_windows.c ${_lu}/libusb/os/windows_common.c
  ${_lu}/libusb/os/windows_usbdk.c ${_lu}/libusb/os/windows_winusb.c)
target_include_directories(usb-1.0-static PRIVATE ${_cfg} ${_lu}/libusb/os)
target_include_directories(usb-1.0-static PUBLIC ${_lu}/libusb)
target_compile_options(usb-1.0-static PRIVATE -w)

# (devourer includes it as libusb-1.0/libusb.h on Windows)
file(COPY ${_lu}/libusb/libusb.h DESTINATION ${_cfg}/include/libusb-1.0)
set(_pcdir ${CMAKE_BINARY_DIR}/pkgconfig)
file(WRITE ${_pcdir}/libusb-1.0.pc
"Name: libusb-1.0\nDescription: libusb (fpvDROID, built in-tree for Windows)\nVersion: 1.0.30\nLibs:\nCflags: -I${_lu}/libusb -I${_cfg}/include\n")
set(ENV{PKG_CONFIG_LIBDIR} ${_pcdir})
set(ENV{PKG_CONFIG_PATH} ${_pcdir})
