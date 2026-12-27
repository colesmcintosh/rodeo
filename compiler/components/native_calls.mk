.PHONY: test-native-calls
test: test-native-calls

# The scalar suite builds the shared probe. Check the first zero test and
# the second divisor evaluation before the checked operation.
native_calls_fixture := struct Point { label: str x: i64 } fn pick(x: i64) -> i64 { return x } \
    fn probe_point(p: Point) -> i64 { return pick(p.x) } \
    fn probe_index(xs: [i64]) -> i64 { return xs[0] } \
    fn probe_div(x: i64, y: i64) -> i64 { return pick(x) / pick(y) }
test-native-calls: test-native-scalar
	$(out)/scalar-probe '$(native_calls_fixture)' calls > $(out)/native-calls.out
	grep -qx '@probe_point native' $(out)/native-calls.out
	grep -Fxq '    return rd_impl_pick(p.as.st->fields[1].as.i);' $(out)/native-calls.out
	grep -qx '@probe_index boxed' $(out)/native-calls.out
	grep -qx '@probe_div native' $(out)/native-calls.out
	test "$$(grep -Fc 'rd_impl_pick(_nv_y)' $(out)/native-calls.out)" = 2
	test "$$(grep -Fc 'rd_abort("division by zero")' $(out)/native-calls.out)" = 2
	grep -Fq 'INT64_MIN' $(out)/native-calls.out
