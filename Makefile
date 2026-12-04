##
## EPITECH PROJECT, 2026
## Makefile
## File description:
## Builds ./raytracer (editor + rendering without a window) with CMake, on Linux and Windows
##

CMAKE ?= cmake

ifeq ($(OS),Windows_NT)
BUILD_DIR = build
else
BUILD_DIR = build-linux
endif

BUILD = $(CMAKE) --build $(BUILD_DIR) --config Release --parallel

all: configure
		$(BUILD) --target raytracer

# GLFW and Dear ImGui are downloaded into the build directory the first time
configure:
		$(CMAKE) -S . -B $(BUILD_DIR) -DRAYTRACER_EDITOR=ON

# Without the editor (no GLFW / ImGui / OpenGL): for a server or a cluster worker
cli:
		$(CMAKE) -S . -B $(BUILD_DIR) -DRAYTRACER_EDITOR=OFF
		$(BUILD) --target raytracer

tests: configure
		$(BUILD) --target editor_tests editor_roundtrip
		$(CMAKE) -E chdir scenes ../tests/bin/editor_tests
		$(CMAKE) -E chdir scenes ../tests/bin/editor_roundtrip --all .
		$(CMAKE) -E chdir scenes ../tests/bin/editor_roundtrip --edit-test

clean:
		-$(CMAKE) --build $(BUILD_DIR) --config Release --target clean

# Also removes the downloaded dependencies
fclean:
		$(CMAKE) -E rm -rf $(BUILD_DIR) tests/bin
		$(CMAKE) -E rm -f raytracer raytracer.exe output.ppm

re: configure
		$(BUILD) --target raytracer --clean-first

.PHONY: all configure cli tests clean fclean re
