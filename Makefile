ARTIFACT = finalday

PLATFORM ?= aarch64le
BUILD_PROFILE ?= debug

CONFIG_NAME = $(PLATFORM)-$(BUILD_PROFILE)
OUTPUT_DIR = build/$(CONFIG_NAME)
TARGET = $(OUTPUT_DIR)/$(ARTIFACT)

CC = qcc -Vgcc_nto$(PLATFORM)
CXX = q++ -Vgcc_nto$(PLATFORM)_cxx
LD = $(CC)

INCLUDES += -Isrc
LIBS += -lm

CCFLAGS_all += -Wall -fmessage-length=0 -g -O0 -fno-builtin
LDFLAGS_all += -g
LIBS_all += $(LIBS)

DEPS = -Wp,-MMD,$(@:%.o=%.d),-MT,$@

rwildcard = $(wildcard $(addprefix $1/*.,$2)) $(foreach d,$(wildcard $1/*),$(call rwildcard,$d,$2))

SRCS = $(call rwildcard, src, c)
OBJS = $(addprefix $(OUTPUT_DIR)/,$(addsuffix .o, $(basename $(SRCS))))

$(OUTPUT_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) -c $(DEPS) -o $@ $(INCLUDES) $(CCFLAGS_all) $<

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(LD) -o $(TARGET) $(LDFLAGS_all) $(OBJS) $(LIBS_all)

all: $(TARGET)

clean:
	rm -fr $(OUTPUT_DIR)

rebuild: clean all

-include $(OBJS:%.o=%.d)