.PHONY: test-task-arenas
test: test-task-arenas

# Keep allocation counting and thread-start failure injection local to this test.
test-task-arenas: $(runtime)/rodeo_rt.c $(runtime)/rodeo_rt.h ../crates/rodeo/tests/task_arenas.c | $(out)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -pthread -Dmalloc=count_malloc -Dpthread_create=test_create -c $< -o $(out)/task-arenas-rt.o
	$(compile) ../crates/rodeo/tests/task_arenas.c $(out)/task-arenas-rt.o -pthread -lm $(LDFLAGS) $(LDLIBS) -o $(out)/task-arenas
	$(out)/task-arenas
