// Runs the upstream Lua test suite (src/testes), one file per state.
// scripts/embed_testes.py builds the sources into the firmware.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include "suite.h"

#ifdef ARDUINO
#include <Arduino.h>
#else
#include <chrono>
#define PROGMEM
#define memcpy_P memcpy
#endif

#include "testes.h"

#ifdef ESP32
// The suite recurses deeply in C. The default 8 KiB loop stack is too small.
SET_LOOP_TASK_STACK_SIZE(48 * 1024);
#endif

struct embedded {
	const testes_file *f;
	size_t pos;
};

static void *emb_open(const char *name) {
	for (const testes_file &f : testes_files) {
		if (strcmp(f.name, name) == 0)
			return new embedded{&f, 0};
	}
	return NULL;
}

static size_t emb_read(void *h, char *buf, size_t n) {
	embedded *e = static_cast<embedded *>(h);
	size_t left = e->f->len - e->pos;
	if (n > left)
		n = left;
	memcpy_P(buf, e->f->data + e->pos, n);
	e->pos += n;
	return n;
}

static void emb_close(void *h) {
	delete static_cast<embedded *>(h);
}

#ifdef ARDUINO

// Let other tasks run now and then. On ESP32, yield() does not let the
// lower-priority idle task run, so use vTaskDelay.
static void idle(void) {
	static unsigned long last;
	unsigned long now = millis();
	if (now - last < 50)
		return;
	last = now;
#ifdef ESP32
	vTaskDelay(1);
#else
	yield();
#endif
}

static void out_write(const char *s, size_t n) {
	Serial.write(reinterpret_cast<const uint8_t *>(s), n);
}

static unsigned long now_ms(void) {
	return millis();
}

#else

#define idle NULL

static void out_write(const char *s, size_t n) {
	fwrite(s, 1, n, stdout);
}

static unsigned long now_ms(void) {
	using namespace std::chrono;
	return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

#endif

static const suite_io io = {emb_open, emb_read, emb_close, out_write, now_ms, idle};
static const char *current;

static size_t heap_limit(void) {
#if defined(ESP32)
	// No cap: Lua may use all free internal RAM. Lua handles a failed
	// allocation, and nothing else allocates while a test runs.
	return 0;
#elif defined(ESP8266)
	// Leave room for the framework and the C library.
	size_t free = ESP.getFreeHeap();
	size_t margin = 16 * 1024;
	return free > 2 * margin ? free - margin : free / 2;
#else
	// SUITE_LIMIT simulates a device heap on the host.
	const char *s = getenv("SUITE_LIMIT");
	return s ? strtoul(s, NULL, 0) : 0;
#endif
}

static size_t free_heap(void) {
#if defined(ESP32) || defined(ESP8266)
	return ESP.getFreeHeap();
#else
	return 0;
#endif
}

// Smallest free stack seen so far, in bytes.
static size_t stack_free(void) {
#if defined(ESP32)
	return uxTaskGetStackHighWaterMark(NULL);
#elif defined(ESP8266)
	return ESP.getFreeContStack();
#else
	return 0;
#endif
}

void setUp(void) {}
void tearDown(void) {}

static void test_file(void) {
	// files.lua needs a writable filesystem through stdio.
	if (strcmp(current, "files.lua") == 0)
		TEST_IGNORE_MESSAGE("needs stdio files");
	suite_result r;
	size_t limit = heap_limit();
	size_t avail = free_heap();
	suite_run(&io, current, limit, &r);
	char info[160];
	snprintf(info, sizeof info,
	    "%s: peak %u bytes, limit %u, free heap %u, stack free %u, %lu ms",
	    current, (unsigned)r.peak, (unsigned)limit, (unsigned)avail,
	    (unsigned)stack_free(), r.ms);
	TEST_MESSAGE(info);
	TEST_ASSERT_TRUE_MESSAGE(r.ok, r.msg);
}

static void run_all(void) {
	UNITY_BEGIN();
	for (size_t i = 0; i < suite_nfiles; i++) {
		current = suite_files[i];
		UnityDefaultTestRun(test_file, current, __LINE__);
	}
	UNITY_END();
}

#ifdef ARDUINO

void setup() {
#ifdef ESP8266
	// Put the loop stack in the heap, sized by CONT_STACKSIZE.
	disable_extra4k_at_link_time();
#endif
	Serial.begin(115200);
	delay(2000);
	run_all();
}

void loop() {}

#else

int main(void) {
	run_all();
	return 0;
}

#endif
