.PHONY: test-boxed-overflow
test: test-boxed-overflow
test-boxed-overflow: $(out)/codegen-dump $(out)/runtime.o
	set -e; for op in neg div rem div0 rem0; do \
		min='(-9223372036854775807 - 1)'; error='integer overflow'; \
		case $$op in \
			neg) expr="-$$min" ;; \
			div) expr="$$min / -1" ;; \
			rem) expr="$$min % -1" ;; \
			div0) expr="$$min / 0"; error='division by zero' ;; \
			rem0) expr="$$min % 0"; error='division by zero' ;; \
		esac; \
		$< "$$expr" 'false && x / z == y' > $(out)/overflow.c; \
		$(compile) -I$(runtime) $(out)/overflow.c $(out)/runtime.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/overflow; \
		rc=0; $(out)/overflow > $(out)/overflow.out 2> $(out)/overflow.err || rc=$$?; \
		test "$$rc" = 1; test ! -s $(out)/overflow.out; \
		printf 'error: %s\n' "$$error" | cmp - $(out)/overflow.err; \
	done
