#pragma once

#include <stddef.h>

// Platform hooks for the test runner. open returns NULL when the file
// does not exist.
struct suite_io {
	void *(*open)(const char *name);
	size_t (*read)(void *h, char *buf, size_t n);
	void (*close)(void *h);
	void (*write)(const char *s, size_t n);
	unsigned long (*millis)(void);
	// Called on every allocation, to feed watchdogs. Keep it cheap. May
	// be NULL. A debug hook would change what the tests see.
	void (*idle)(void);
};

struct suite_result {
	bool ok;
	size_t peak;  // peak Lua heap in bytes
	unsigned long ms;
	char msg[512];
};

// Run one file of the Lua test suite in a new state, with _soft, _port
// and _nomsg set. limit caps the Lua heap in bytes; 0 means no cap.
bool suite_run(const suite_io *io, const char *file, size_t limit, suite_result *r);

// Files from testes/all.lua, in the same order.
extern const char *const suite_files[];
extern const size_t suite_nfiles;
