# The selftest of an item, for the developer, in no delivery: its objects but
# its main, its TEST and radio_check.c, whose __wrap_ functions stand before
# those of WRAP. make selftest: obj/<item>-selftest
WRAP = warn_bound item_tx sky_is_on sky_takes sky_off sky_put
CHECKED = $(filter-out obj/%_main.o,$(OBJ)) $(TEST:%.c=obj/%.o) obj/radio_check.o
vpath radio_check.c ../sat/src

selftest: obj/$(EXE)-selftest

obj/$(EXE)-selftest: $(CHECKED) $(IO)/libio_clownix.a
	$(CC) $(CFLAGS) $(LDFLAGS) $(WRAP:%=-Wl,--wrap=%) $(CHECKED) -o $@ -L$(IO) -lio_clownix $(LIBS)
