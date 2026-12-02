##
## EPITECH PROJECT, 2026
## Makefile
## File description:
## Compile the project
##

# The scene editor is built with CMake (GLFW + Dear ImGui downloaded once).
# Its executable lands at the root of the repository, next to ./raytracer.
CMAKE ?= cmake
EDITOR_RUN = $(CMAKE) --build $(EDITOR_BUILD) --config Release --parallel

ifeq ($(OS),Windows_NT)

# Windows: only the editor (the CLI raytracer uses POSIX sockets, build it with WSL)
EDITOR_BUILD = editor/build

all: editor

clean: editor_clean

fclean: editor_fclean

re: editor_re

else

PROJECT_NAME = raytracer
CXX = clang++
CXXFLAGS = -std=c++17 -Wall -Wextra -Werror -O3 -pthread -MMD -MP
INCL = -I include/
SRC = main.cpp $(shell find src -name "*.cpp")
OBJ = $(SRC:.cpp=.o)
DEP = $(OBJ:.o=.d)
EDITOR_BUILD = editor/build-linux

all: $(PROJECT_NAME)

$(PROJECT_NAME): $(OBJ)
		$(CXX) -o $(PROJECT_NAME) $(OBJ) $(CXXFLAGS)

%.o: %.cpp
		$(CXX) $(CXXFLAGS) $(INCL) -c $< -o $@

clean:
		@rm -f $(OBJ) $(DEP)

fclean: clean
		@rm -f $(PROJECT_NAME)
		@rm -f output.ppm
		@rm -f *~ *# coding-style-reports.log

re: fclean all

cs: fclean
		coding-style . .
		cat coding-style-reports.log
		rm -f coding-style-reports.log

debug: CXXFLAGS += -g3 -O0
debug: re

-include $(DEP)

endif

# ---------- Scene editor ----------
editor_configure:
		$(CMAKE) -S editor -B $(EDITOR_BUILD)

editor: editor_configure
		$(EDITOR_RUN) --target raytracer_editor

editor_tests: editor_configure
		$(EDITOR_RUN) --target editor_tests editor_roundtrip
		$(CMAKE) -E chdir scenes ../editor/bin/editor_tests

editor_clean:
		-$(CMAKE) --build $(EDITOR_BUILD) --config Release --target clean

editor_fclean:
		$(CMAKE) -E rm -rf $(EDITOR_BUILD) editor/bin
		$(CMAKE) -E rm -f raytracer_editor raytracer_editor.exe

editor_re: editor_configure
		$(EDITOR_RUN) --target raytracer_editor --clean-first

.PHONY: all clean fclean re cs debug editor_configure editor editor_tests \
		editor_clean editor_fclean editor_re
