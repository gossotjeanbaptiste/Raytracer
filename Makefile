##
## EPITECH PROJECT, 2026
## Makefile
## File description:
## Compile the project
##

PROJECT_NAME = raytracer
CXX = clang++
CXXFLAGS = -std=c++17 -Wall -Wextra -Werror -O3 -pthread -MMD -MP
INCL = -I include/
SRC = main.cpp $(shell find src -name "*.cpp")
OBJ = $(SRC:.cpp=.o)
DEP = $(OBJ:.o=.d)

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

.PHONY: all clean fclean re cs debug
