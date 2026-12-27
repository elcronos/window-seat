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

# The raindrops and the light in the clouds have to come out the same on every computer, so these two do without the
# shortcuts of the others. See src/film/rain.cpp.
build/rain.o build/cloud_light: override CXXFLAGS = -O3 -fno-fast-math -ffp-contract=off -fno-math-errno

$(PROGRAMS):
	@mkdir -p build
	$(CXX) $(COMMON) $(CXXFLAGS) -o $@ $(filter %.cpp %.o,$^) $(LIBS)
build/rain.o: src/film/rain.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(COMMON) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -rf build
.PHONY: all clean
