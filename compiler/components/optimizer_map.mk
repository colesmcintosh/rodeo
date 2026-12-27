components += optimizer_map

$(out)/test-optimizer_map: lexer.c lexer.h expr.c expr.h parser_internal.h

.PHONY: test-map-probe
test: test-map-probe
test-map-probe: $(out)/test-optimizer_map
	$< 'm.set(k, m.get_or(k, 0) + 1)' clear > $(out)/map.out
	printf '+' | cmp - $(out)/map.out
	$< 'm.set(k, m.get_or(k, 0) + 1)' shadowed > $(out)/map.out
	printf fallback | cmp - $(out)/map.out
