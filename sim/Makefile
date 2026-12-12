# PC simulator of the Pusk screens (launcher and shop): compiles firmware/src/ui.cpp against LovyanGFX for Linux
# and renders every screen to sim/out/*.png (no device needed).  make && ./view.py
LGFX ?= ../firmware/.pio/libdeps/cardputer/LovyanGFX
CXXFLAGS = -std=c++17 -O1 -g -ffunction-sections -fdata-sections -DLGFX_LINUX_FB -I$(LGFX)/src -I../common -I../firmware/src -I../shop/src -I. -w
LIBSRC = $(wildcard $(LGFX)/src/lgfx/v1/*.cpp)
LIBOBJ = $(patsubst $(LGFX)/src/lgfx/v1/%.cpp,build/lgfx_%.o,$(LIBSRC)) build/miniz.o build/pngle.o build/qrcode.o build/tjpgd.o build/qoi.o

# The shop's screens need a catalog file: make it with shoptool from the M5Burner list
# (curl -o burner.json https://m5burner-api.m5stack.com/api/firmware).
CATALOG ?= catalog.tsv

$(shell mkdir -p build out)

all: build/sim build/shopsim build/shoptool
	@mkdir -p out
	./build/sim out
	@if [ -f $(CATALOG) ]; then ./build/shopsim $(CATALOG) out; else echo "no $(CATALOG): the shop's screens are skipped"; fi

build/lgfx_%.o: $(LGFX)/src/lgfx/v1/%.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: $(LGFX)/src/lgfx/utility/lgfx_%.c
	@mkdir -p build
	$(CC) -O1 -w -I$(LGFX)/src -c $< -o $@

build/kit.o: ../common/kit.cpp ../common/kit.h ../common/fonts.h ../common/icons.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/ui.o: ../firmware/src/ui.cpp ../firmware/src/ui.h ../common/kit.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/main.o: main.cpp ../firmware/src/ui.h ../common/kit.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/shop_ui.o: ../shop/src/shop_ui.cpp ../shop/src/shop_ui.h ../shop/src/catalog.h ../common/kit.h ../common/fonts_shop.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/catalog.o: ../shop/src/catalog.cpp ../shop/src/catalog.h ../shop/src/jsonsax.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/shopsim.o: shopsim.cpp ../shop/src/shop_ui.h ../shop/src/catalog.h ../common/kit.h
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/shopsim: build/shopsim.o build/shop_ui.o build/catalog.o build/kit.o $(LIBOBJ)
	$(CXX) -Wl,--gc-sections -o $@ $^ -lpthread

build/shoptool: shoptool.cpp ../shop/src/catalog.cpp ../shop/src/catalog.h ../shop/src/jsonsax.h ../shop/src/image.h
	$(CXX) -std=c++17 -O1 -g -Wall -I../shop/src shoptool.cpp ../shop/src/catalog.cpp -o $@

build/sim: build/main.o build/ui.o build/kit.o $(LIBOBJ)
	$(CXX) -Wl,--gc-sections -o $@ $^ -lpthread

clean:
	rm -rf build out
