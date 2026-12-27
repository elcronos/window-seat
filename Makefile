# Builds the C++ programs into build/. Called by render.sh; you should not need to run it yourself.
CXX ?= g++
CXXFLAGS ?= -O3 -ffast-math
COMMON = -std=c++17 -Isrc

ifeq ($(shell uname -s),Darwin)
  # Apple's compiler needs OpenMP from Homebrew: brew install libomp
  OMP := $(shell brew --prefix libomp 2>/dev/null)
  COMMON += $(if $(filter arm64,$(shell uname -m)),-mcpu=native,-march=native)
  COMMON += -Xpreprocessor -fopenmp -I$(OMP)/include
  LIBS = -L$(OMP)/lib -lomp
else
  COMMON += -march=native -fopenmp
  ifeq ($(shell uname -m),x86_64)
    COMMON += -mprefer-vector-width=512
  endif
endif

PROGRAMS = build/film build/cloud_shape build/cloud_light build/surroundings
all: $(PROGRAMS)

HEADERS = $(wildcard src/*.h src/*/*.h)
build/film: src/film/film.cpp build/rain.o $(HEADERS)
build/cloud_shape: src/clouds/shape.cpp $(HEADERS)
build/cloud_light: src/clouds/light.cpp $(HEADERS)
build/surroundings: src/clouds/surroundings.cpp $(HEADERS)

$(PROGRAMS):
	@mkdir -p build
	$(CXX) $(COMMON) $(CXXFLAGS) -o $@ $(filter %.cpp %.o,$^) $(LIBS)

# The raindrops have to come out the same on every computer, so this file does without the shortcuts of the others.
build/rain.o: src/film/rain.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(COMMON) -O2 -fno-fast-math -ffp-contract=off -c -o $@ $<

clean:
	rm -rf build
.PHONY: all clean
