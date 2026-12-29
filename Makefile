#
# Makefile
#
#命令行执行下面三行
#export PATH=$PATH:/home/ubuntu/100ask/T113s4_Lvgl9-Class_TinaSDK-V1/prebuilt/rootfsbuilt/arm/toolchain-sunxi-glibc-gcc-830/toolchain/bin
#export CROSS_COMPILE=arm-openwrt-linux-gnueabi
#export STAGING_DIR=/home/ubuntu/100ask/T113s4_Lvgl9-Class_TinaSDK-V1/out/t113_s4/100ask_lvgl9/openwrt/staging_dir/target

CC 			?= gcc
CXX 			?= g++
#CC 				= aarch64-linux-gnu-gcc
#CXX 			= aarch64-linux-gnu-g++
LVGL_DIR_NAME 	?= lvgl
LVGL_DIR 		?= .

WARNINGS		:= -Wall -Wshadow -Wundef -Wmissing-prototypes -Wno-discarded-qualifiers -Wextra -Wno-unused-function -Wno-error=strict-prototypes -Wpointer-arith \
					-fno-strict-aliasing -Wno-error=cpp -Wuninitialized -Wmaybe-uninitialized -Wno-unused-parameter -Wno-missing-field-initializers -Wtype-limits \
					-Wsizeof-pointer-memaccess -Wno-format-nonliteral -Wno-cast-qual -Wunreachable-code -Wno-switch-default -Wreturn-type -Wmultichar -Wformat-security \
					-Wno-ignored-qualifiers -Wno-error=pedantic -Wno-sign-compare -Wno-error=missing-prototypes -Wdouble-promotion -Wclobbered -Wdeprecated -Wempty-body \
					-Wshift-negative-value -Wstack-usage=2048 -Wno-unused-value -std=gnu99
CFLAGS 			?= -O0 -g1 -I$(LVGL_DIR)/ $(WARNINGS)

# Resolve FFmpeg headers and libraries from the same pkg-config installation.
# Bare -lav* flags can otherwise select a different installation from the headers.
FFMPEG_PACKAGES  := libavformat libavcodec libavutil libswscale
FFMPEG_CFLAGS    := $(shell pkg-config --cflags $(FFMPEG_PACKAGES) 2>/dev/null)
FFMPEG_LIBS      := $(shell pkg-config --libs $(FFMPEG_PACKAGES) 2>/dev/null)
CPPFLAGS        += $(FFMPEG_CFLAGS)

# Raspberry Pi ARM64 ONNX Runtime SDK; override on the make command line.
ORT_ROOT        ?= /home/wuyue/opt/onnxruntime-linux-aarch64-1.19.2
OPENCV_CFLAGS   := $(shell pkg-config --cflags opencv4 2>/dev/null)
CXXFLAGS        += -O3 -g1 -std=c++17 -Wall -Wextra -pthread -I$(LVGL_DIR)/ -I$(ORT_ROOT)/include $(OPENCV_CFLAGS)

#CFLAGS += -I$(LVGL_DIR)/mqtt/kawaii-mqtt/common/log \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/common \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/platform/linux \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/mqtt \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/network/mbedtls/include \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/network \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/mqttclient \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/network/mbedtls/wrapper \
#          -I$(LVGL_DIR)/mqtt/kawaii-mqtt/network/mbedtls/include/mbedtls \
#          -I$(LVGL_DIR)/mqtt/include

LDFLAGS 		?= -lm -lstdc++ -lz -lpthread
LDFLAGS 		+= $(FFMPEG_LIBS) -lpigpio -lrt
LDFLAGS         += -L$(ORT_ROOT)/lib -Wl,-rpath,$(ORT_ROOT)/lib -lonnxruntime \
                   -lopencv_dnn -lopencv_imgproc -lopencv_core
BIN 			= lvgl_YOLO
BUILD_DIR 		= ./build
BUILD_OBJ_DIR 	= $(BUILD_DIR)/obj
BUILD_BIN_DIR 	= $(BUILD_DIR)/bin

prefix 			?= /usr
bindir 			?= $(prefix)/bin

#Collect the files to compile
MAINSRC          = ./main.c

include $(LVGL_DIR)/lvgl/lvgl.mk

# 不编译未使用的 LVGL 示例和演示程序
#CSRCS := $(filter-out $(LVGL_PATH)/demos/%,$(CSRCS))
#CSRCS := $(filter-out $(LVGL_PATH)/examples/%,$(CSRCS))

# lv_conf.h 中 ThorVG 已关闭，不编译其 C++ 源码
#CXXSRCS := $(filter-out $(LVGL_PATH)/src/libs/thorvg/%,$(CXXSRCS))

CSRCS 			+=$(LVGL_DIR)/mouse_cursor_icon.c 
CSRCS 			+=$(LVGL_DIR)/ui_main.c 
CSRCS 			+=$(LVGL_DIR)/page1.c 
CSRCS 			+=$(LVGL_DIR)/page2.c 
CSRCS 			+=$(LVGL_DIR)/page_pic.c 
CSRCS 			+=$(LVGL_DIR)/page_rain.c 
CSRCS 			+=$(LVGL_DIR)/camera_preview.c 
#CSRCS 			+=$(LVGL_DIR)/mqtt.c 
CSRCS 			+=$(LVGL_DIR)/serial_init.c 
CSRCS 			+=$(LVGL_DIR)/servo_control.c 
CXXSRCS         +=$(LVGL_DIR)/yolo_inference.cpp
CXXSRCS         +=$(LVGL_DIR)/performance_report.cpp

# FreeType custom configuration header file
 CFLAGS += -DFT2_BUILD_LIBRARY
 #CFLAGS += -DFT_CONFIG_MODULES_H="<lvgl/src/libs/freetype/ftmodule.h>"
 #CFLAGS += -DFT_CONFIG_OPTIONS_H="<lvgl/src/libs/freetype/ftoption.h>"
 #CFLAGS += -DFT_CONFIG_MODULES_H="<freetype/config/ftmodule.h>"
 #CFLAGS += -DFT_CONFIG_OPTIONS_H="<freetype/config/ftoption.h>"
 # FreeType include path
 CFLAGS += -Ifreetype/include
 # FreeType C source file
 # 如果在 lv_conf.h 中打开了宏 LV_FREETYPE_USE_LVGL_PORT 那么需要去掉 ftsystem.c
#  FT_CSRCS += freetype/src/base/ftsystem.c
 FT_CSRCS += freetype/src/autofit/autofit.c
 FT_CSRCS += freetype/src/base/ftbase.c
 FT_CSRCS += freetype/src/base/ftbbox.c
 FT_CSRCS += freetype/src/base/ftbitmap.c
 FT_CSRCS += freetype/src/base/ftdebug.c
 FT_CSRCS += freetype/src/base/ftglyph.c
 FT_CSRCS += freetype/src/base/ftinit.c
 FT_CSRCS += freetype/src/base/ftmm.c
 FT_CSRCS += freetype/src/bdf/bdf.c
 FT_CSRCS += freetype/src/cache/ftcache.c
 FT_CSRCS += freetype/src/cff/cff.c
 FT_CSRCS += freetype/src/cid/type1cid.c
 FT_CSRCS += freetype/src/gzip/ftgzip.c
 FT_CSRCS += freetype/src/lzw/ftlzw.c
 FT_CSRCS += freetype/src/sfnt/sfnt.c
 FT_CSRCS += freetype/src/pcf/pcf.c
 FT_CSRCS += freetype/src/pfr/pfr.c
 FT_CSRCS += freetype/src/psaux/psaux.c
 FT_CSRCS += freetype/src/pshinter/pshrec.c
 FT_CSRCS += freetype/src/pshinter/pshalgo.c
 FT_CSRCS += freetype/src/pshinter/pshglob.c
 FT_CSRCS += freetype/src/pshinter/pshmod.c
 FT_CSRCS += freetype/src/psnames/psmodule.c
 FT_CSRCS += freetype/src/raster/raster.c
 FT_CSRCS += freetype/src/sdf/sdf.c
 FT_CSRCS += freetype/src/svg/svg.c
 FT_CSRCS += freetype/src/type1/type1.c
 FT_CSRCS += freetype/src/type42/type42.c
 FT_CSRCS += freetype/src/winfonts/winfnt.c
 FT_CSRCS += freetype/src/smooth/smooth.c
 FT_CSRCS += freetype/src/truetype/truetype.c
 CSRCS += $(FT_CSRCS)


#CSRCS += $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/mqttclient/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/network/mbedtls/library/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/network/mbedtls/wrapper/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/network/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/mqtt/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/platform/linux/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/common/log/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/common/log/arch/linux/*.c) \
#         $(wildcard $(LVGL_DIR)/mqtt/kawaii-mqtt/common/*.c)

OBJEXT 			?= .o

AOBJS 			= $(ASRCS:.S=$(OBJEXT))
COBJS 			= $(CSRCS:.c=$(OBJEXT))
CXXOBJS 		= $(CXXSRCS:.cpp=$(OBJEXT))

MAINOBJ 		= $(MAINSRC:.c=$(OBJEXT))

SRCS 			= $(ASRCS) $(CSRCS) $(CXXSRCS) $(MAINSRC)
OBJS 			= $(AOBJS) $(COBJS) $(CXXOBJS) $(MAINOBJ)
TARGET 			= $(addprefix $(BUILD_OBJ_DIR)/, $(patsubst ./%, %, $(OBJS)))

## MAINOBJ -> OBJFILES


all: default

.PHONY: all default clean install uninstall inference-deps test-performance

inference-deps:
	@pkg-config --exists opencv4 || { echo "OpenCV development files missing: install libopencv-dev and pkg-config"; exit 1; }
	@pkg-config --exists $(FFMPEG_PACKAGES) || { echo "FFmpeg development files missing: install libavformat-dev libavcodec-dev libavutil-dev libswscale-dev"; exit 1; }
	@test -f "$(ORT_ROOT)/include/onnxruntime_cxx_api.h" || { echo "ORT header missing; set ORT_ROOT to the extracted ARM64 SDK"; exit 1; }
	@test -f "$(ORT_ROOT)/lib/libonnxruntime.so" || { echo "ORT shared library missing under $(ORT_ROOT)/lib"; exit 1; }

$(BUILD_OBJ_DIR)/yolo_inference.o: yolo_inference.h performance_report.h | inference-deps
$(BUILD_OBJ_DIR)/performance_report.o: performance_report.h
$(BUILD_OBJ_DIR)/page_pic.o: page_pic.h camera_preview.h yolo_inference.h
$(BUILD_OBJ_DIR)/camera_preview.o: camera_preview.h
$(BUILD_OBJ_DIR)/main.o: page_pic.h

# This also rebuilds old objects created before dependency files were enabled.
$(TARGET): Makefile lv_conf.h

# Keep local variables/line numbers available at the observed crash site.
$(filter %/lv_ffmpeg.o,$(TARGET)): CFLAGS += -g3 -fno-omit-frame-pointer

$(BUILD_OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	@$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MD -MP -c $< -o $@
	@echo "CXX $<"

$(BUILD_OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	@$(CC) $(CPPFLAGS) $(CFLAGS) -MD -MP -c $< -o $@
	@echo "CC $<"

$(BUILD_OBJ_DIR)/%.o: %.S
	@mkdir -p $(dir $@)
	@$(CC) $(CPPFLAGS) $(CFLAGS) -MD -MP -c $< -o $@
	@echo "CC $<"


default: $(TARGET) | inference-deps
	@mkdir -p $(dir $(BUILD_BIN_DIR)/)
	$(CXX) -o $(BUILD_BIN_DIR)/$(BIN) $(TARGET) $(LDFLAGS)

clean: 
	rm -rf $(BUILD_DIR)

install:
	install -d $(DESTDIR)$(bindir)
	install $(BUILD_BIN_DIR)/$(BIN) $(DESTDIR)$(bindir)

uninstall:
	$(RM) -r $(addprefix $(DESTDIR)$(bindir)/,$(BIN))

# Statistics/CSV regression tests; no camera, LVGL or ONNX model required.
test-performance: $(BUILD_DIR)/tests/performance_report_test
	@$(BUILD_DIR)/tests/performance_report_test

$(BUILD_DIR)/tests/performance_report_test: tests/performance_report_test.cpp performance_report.cpp performance_report.h
	@mkdir -p $(dir $@)
	$(CXX) -O2 -g -std=c++17 -Wall -Wextra -I. tests/performance_report_test.cpp performance_report.cpp -o $@

# Include system headers too, so FFmpeg SDK updates invalidate affected objects.
-include $(TARGET:.o=.d)
