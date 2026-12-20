BUILD := build
CXXFLAGS ?= -O2 -Wall -Wextra
CFLAGS ?= -O2
COMPILE = $(CXX) -std=c++20 -Iinclude $(CPPFLAGS) $(CXXFLAGS)
OBJECTS := $(patsubst src/%.cpp,$(BUILD)/%.o,$(wildcard src/*.cpp)) $(BUILD)/xpress8.o
TESTS := $(patsubst test/fixtures/%.bin,check-%,$(wildcard test/fixtures/*.bin))
XPRESS_TESTS := $(patsubst test/fixtures/%.xpr,check-xpress-%,$(wildcard test/fixtures/*.xpr))

all: $(BUILD)/libbinxml.a $(BUILD)/binxml_dump

$(BUILD)/%.o: src/%.cpp include/binxml.hpp src/internal.hpp
	@mkdir -p $(@D)
	$(COMPILE) -c -o $@ $<

$(BUILD)/xpress.o: src/xpress8_compat.h

# Vendored ESE code, compiled as C without warnings.
$(BUILD)/xpress8.o: src/xpress8.c src/xpress8_compat.h $(wildcard src/xpress8/*.c src/xpress8/*.h src/xpress8/*.i)
	@mkdir -p $(@D)
	$(CXX) -x c $(CPPFLAGS) $(CFLAGS) -w -c -o $@ $<

$(BUILD)/libbinxml.a: $(OBJECTS)
	$(AR) rcs $@ $^

$(BUILD)/binxml_dump: tools/binxml_dump.cpp include/binxml.hpp $(BUILD)/libbinxml.a
	$(COMPILE) $(LDFLAGS) -o $@ $< $(BUILD)/libbinxml.a

check: $(TESTS) $(XPRESS_TESTS)

$(TESTS): check-%: $(BUILD)/binxml_dump
	@mkdir -p $(BUILD)/test
	@$(BUILD)/binxml_dump test/fixtures/$*.bin >$(BUILD)/test/$*.out 2>/dev/null
	@cmp $(BUILD)/test/$*.out test/fixtures/$*.txt

$(XPRESS_TESTS): check-xpress-%: $(BUILD)/binxml_dump
	@mkdir -p $(BUILD)/test
	@$(BUILD)/binxml_dump -x test/fixtures/$*.xpr >$(BUILD)/test/$*.xpr.out 2>/dev/null
	@cmp $(BUILD)/test/$*.xpr.out test/fixtures/$*.txt

clean:
	rm -rf $(BUILD)

.PHONY: all check clean $(TESTS) $(XPRESS_TESTS)
