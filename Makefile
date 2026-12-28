# 定义变量
CC = gcc
# 允许打包工具通过环境变量覆盖优化参数；项目自身的警告与头文件路径始终追加
CFLAGS ?= -O2
# -Wno-stringop-truncation：固定长度字段的 strncpy 截断是刻意的，
# 大量替换前先压掉 -O2 下才会出现的这批误报（见 devlog/TODO.md）
CFLAGS += -Wall -Wno-stringop-truncation \
          -Isrc -Isrc/account -Isrc/config -Isrc/version -Isrc/home -Isrc/mod
# 自动生成头文件依赖：结构体布局变化时，所有包含该头文件的 .o 都必须重编
CFLAGS += -MMD -MP
# 默认带上 FULL RELRO；打包工具设置了 LDFLAGS 时以它为准
LDFLAGS ?= -Wl,-z,relro,-z,now
LIBS = -lncursesw -lcjson -lcurl -lpthread
TARGET = tmcl
# 安装前缀：手动安装默认 /usr/local，打包时传 PREFIX=/usr
PREFIX ?= /usr/local

# 查找所有源文件（包括子目录）
SOURCES := $(wildcard src/*.c) \
           $(wildcard src/home/*.c) \
           $(wildcard src/account/*.c) \
           $(wildcard src/config/*.c) \
           $(wildcard src/version/*.c) \
           $(wildcard src/mod/*.c) \
           $(wildcard src/common/*.c)

# 生成对应的目标文件路径
OBJS := $(patsubst src/%,build/%,$(SOURCES:.c=.o))
DEPS := $(OBJS:.o=.d)

# 默认目标
all: $(TARGET)

# 链接目标文件生成可执行文件
$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

# 编译每个 .c 文件为 .o 文件
build/%.o: src/%.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

-include $(DEPS)

# 清理生成的文件
clean:
	rm -rf build/* $(TARGET)

# 安装
# DESTDIR 供打包工具把文件装进临时目录，PREFIX 决定系统内路径
install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/$(TARGET)

# 卸载
uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(TARGET)

# 声明伪目标
.PHONY: all clean install uninstall
