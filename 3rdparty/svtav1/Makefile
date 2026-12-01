# v4.3.1 from https://github.com/AOMediaCodec/SVT-AV1 (Source/App, test, Docs and googletest are not imported)
# Built by its own CMake project: hundreds of sources with per-file SIMD flags
library_name := svtav1
dirs.root := ../..
include $(dirs.root)/make/default.mak

svtav1.mode := $(if $(debug),debug,release)
svtav1.platform := $(platform)$(if $(arch),_$(arch),)
svtav1.submode := $(if $(pic),_pic,)$(if $(static_runtime),_static,)
svtav1.libs := $(abspath $(dirs.root)/lib/$(svtav1.platform)/$(svtav1.mode)$(svtav1.submode))
svtav1.objs := $(abspath $(dirs.root)/obj/$(svtav1.platform)/$(svtav1.mode)$(svtav1.submode)/svtav1)
svtav1.target := $(svtav1.libs)/libsvtav1.a

svtav1.cmake.flags := -G Ninja -DCMAKE_BUILD_TYPE=$(if $(debug),Debug,Release) \
  -DCMAKE_OUTPUT_DIRECTORY=$(svtav1.objs)/out \
  -DBUILD_SHARED_LIBS=OFF -DBUILD_APPS=OFF -DBUILD_TESTING=OFF -DLOG_QUIET=ON -DEXCLUDE_HASH=ON \
  -DCMAKE_POSITION_INDEPENDENT_CODE=$(if $(pic),ON,OFF)
# NDK toolchain leaves release flags empty: without them everything (thin LTO bitcode included) is built at -O0
svtav1.cmake.flags += $(if $(debug),,-DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG" -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG")

ifeq ($(platform),android)
svtav1.cmake.flags += -DCMAKE_TOOLCHAIN_FILE=$(android.ndk)/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=$(arch) -DANDROID_PLATFORM=21
# NDK clang accepts -mavx512f for any target, so the check enables x86 code on arm
ifneq ($(filter arm%,$(arch)),)
svtav1.cmake.flags += -DENABLE_AVX512=OFF
endif
endif

all: $(svtav1.target)

$(svtav1.target): CMakeLists.txt
	cmake -S . -B $(svtav1.objs) $(svtav1.cmake.flags) > /dev/null
	cmake --build $(svtav1.objs) --target SvtAv1Enc
	mkdir -p $(svtav1.libs)
	cp $(svtav1.objs)/out/libSvtAv1Enc.a $@

deps: all

clean:
	cmake -E rm -rf $(svtav1.objs)/out $(svtav1.target)

.PHONY: all deps clean
