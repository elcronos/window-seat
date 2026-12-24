# Builds the C++ programs into build/. Called by render.sh; you should not need to run it yourself.
CXX ?= g++
CXXFLAGS ?= -O3 -ffast-math
FLAGS = -std=c++17 $(CXXFLAGS) -Isrc

ifeq ($(shell uname -s),Darwin)
  # Apple's compiler needs OpenMP from Homebrew: brew install libomp
  OMP := $(shell brew --prefix libomp 2>/dev/null)
  FLAGS += $(if $(filter arm64,$(shell uname -m)),-mcpu=native,-march=native)
  FLAGS += -Xpreprocessor -fopenmp -I$(OMP)/include
  LIBS = -L$(OMP)/lib -lomp
else
  FLAGS += -march=native -fopenmp
  ifeq ($(shell uname -m),x86_64)
    FLAGS += -mprefer-vector-width=512
  endif
endif

PROGRAMS = build/film build/cloud_shape build/cloud_light build/surroundings
all: $(PROGRAMS)

HEADERS = $(wildcard src/*.h src/*/*.h)
build/film: src/film/film.cpp $(HEADERS)
build/cloud_shape: src/clouds/shape.cpp $(HEADERS)
build/cloud_light: src/clouds/light.cpp $(HEADERS)
build/surroundings: src/clouds/surroundings.cpp $(HEADERS)

$(PROGRAMS):
	@mkdir -p build
	$(CXX) $(FLAGS) -o $@ $< $(LIBS)

clean:
	rm -rf build
.PHONY: all clean
