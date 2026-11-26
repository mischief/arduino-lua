// Lua C API and configuration checks for this build.

#include <lua.hpp>

extern "C" {
#include "ldo.h"  // LUAI_MAXCCALLS
}
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include <stdio.h>

#ifdef ARDUINO
#include <Arduino.h>
#endif

#ifdef ESP32
SET_LOOP_TASK_STACK_SIZE(32 * 1024);
#endif

static lua_State *L;

void setUp(void) {
	L = luaL_newstate();
	luaL_openlibs(L);
}

void tearDown(void) {
	lua_close(L);
}

// Run code that returns one value and leave it on the stack.
static void eval(const char *code) {
	int st = luaL_dostring(L, code);
	TEST_ASSERT_EQUAL_MESSAGE(LUA_OK, st, st == LUA_OK ? "" : lua_tostring(L, -1));
}

static void test_version(void) {
	TEST_ASSERT_EQUAL(505, LUA_VERSION_NUM);
	eval("return _VERSION");
	TEST_ASSERT_EQUAL_STRING("Lua 5.5", lua_tostring(L, -1));
#if defined(ESP32) || defined(ESP8266)
	unsigned long t = micros();
	lua_State *S = luaL_newstate();
	luaL_openlibs(S);
	t = micros() - t;
	lua_close(S);
	char msg[96];
#ifdef ESP32
	snprintf(msg, sizeof msg, "free heap %u, free psram %u, new state with libs %lu us",
	    (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram(), t);
#else
	snprintf(msg, sizeof msg, "free heap %u, new state with libs %lu us",
	    (unsigned)ESP.getFreeHeap(), t);
#endif
	TEST_MESSAGE(msg);
#endif
}

static void test_32bit_numbers(void) {
	TEST_ASSERT_EQUAL(4, sizeof(lua_Integer));
	TEST_ASSERT_EQUAL(4, sizeof(lua_Number));
	eval("return math.maxinteger == 0x7fffffff and math.maxinteger + 1 == math.mininteger");
	TEST_ASSERT_TRUE(lua_toboolean(L, -1));
	// 2^24 + 1 is not exact in a 32-bit float.
	eval("return 16777217.0 == 16777216.0");
	TEST_ASSERT_TRUE(lua_toboolean(L, -1));
}

static void test_integer_division(void) {
	eval("return 7 // 2, -7 // 2, 7 % -3, 3 / 2");
	TEST_ASSERT_EQUAL(3, lua_tointeger(L, -4));
	TEST_ASSERT_EQUAL(-4, lua_tointeger(L, -3));
	TEST_ASSERT_EQUAL(-2, lua_tointeger(L, -2));
	TEST_ASSERT_EQUAL_FLOAT(1.5f, (float)lua_tonumber(L, -1));
}

static void test_tonumber_hex(void) {
	eval("return tonumber('0x'), tonumber('  -0x '), tonumber('0x10'), tonumber('0x1p4')");
	TEST_ASSERT_TRUE(lua_isnil(L, -4));
	TEST_ASSERT_TRUE(lua_isnil(L, -3));
	TEST_ASSERT_EQUAL(16, lua_tointeger(L, -2));
	TEST_ASSERT_EQUAL_FLOAT(16.0f, (float)lua_tonumber(L, -1));
}

static void test_syntax_error(void) {
	TEST_ASSERT_EQUAL(LUA_ERRSYNTAX, luaL_loadstring(L, "x = = 1"));
}

static void test_runtime_error(void) {
	TEST_ASSERT_EQUAL(LUA_OK, luaL_loadstring(L, "error('boom')"));
	TEST_ASSERT_EQUAL(LUA_ERRRUN, lua_pcall(L, 0, 0, 0));
	TEST_ASSERT_NOT_NULL(strstr(lua_tostring(L, -1), "boom"));
}

static int add(lua_State *L) {
	lua_pushinteger(L, luaL_checkinteger(L, 1) + luaL_checkinteger(L, 2));
	return 1;
}

static void test_c_function(void) {
	lua_register(L, "add", add);
	eval("return add(40, 2)");
	TEST_ASSERT_EQUAL(42, lua_tointeger(L, -1));
	TEST_ASSERT_NOT_EQUAL(LUA_OK, luaL_dostring(L, "return add('x', 1)"));
}

static void test_coroutine_from_c(void) {
	lua_State *co = lua_newthread(L);
	TEST_ASSERT_EQUAL(LUA_OK,
	    luaL_loadstring(co, "local a = coroutine.yield(1) return a * 2"));
	int nres;
	TEST_ASSERT_EQUAL(LUA_YIELD, lua_resume(co, L, 0, &nres));
	TEST_ASSERT_EQUAL(1, nres);
	TEST_ASSERT_EQUAL(1, lua_tointeger(co, -1));
	lua_pop(co, nres);
	lua_pushinteger(co, 21);
	TEST_ASSERT_EQUAL(LUA_OK, lua_resume(co, L, 1, &nres));
	TEST_ASSERT_EQUAL(42, lua_tointeger(co, -1));
	TEST_ASSERT_EQUAL(LUA_OK, lua_closethread(co, L));
}

// Lua 5.5 language changes.
static void test_global_declarations(void) {
	TEST_ASSERT_EQUAL(LUA_ERRSYNTAX, luaL_loadstring(L, "global x; y = 1"));
	eval("global x <const> = 10; return x");
	TEST_ASSERT_EQUAL(10, lua_tointeger(L, -1));
}

static void test_readonly_for_variable(void) {
	TEST_ASSERT_EQUAL(LUA_ERRSYNTAX, luaL_loadstring(L, "for i = 1, 2 do i = 3 end"));
}

static void test_gc_modes(void) {
	TEST_ASSERT_EQUAL(LUA_GCINC, lua_gc(L, LUA_GCGEN));
	TEST_ASSERT_EQUAL(LUA_GCGEN, lua_gc(L, LUA_GCINC));
	eval("local t = {} for i = 1, 100 do t[i] = {i} end t = nil "
	     "collectgarbage() return collectgarbage('count')");
	TEST_ASSERT_TRUE(lua_tonumber(L, -1) > 0);
}

struct capped {
	size_t cur, limit;
};

static void *capped_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
	capped *c = static_cast<capped *>(ud);
	if (ptr == NULL)
		osize = 0;
	if (nsize == 0) {
		free(ptr);
		c->cur -= osize;
		return NULL;
	}
	if (nsize > osize && c->cur - osize + nsize > c->limit)
		return NULL;
	void *p = realloc(ptr, nsize);
	if (p != NULL)
		c->cur = c->cur - osize + nsize;
	return p;
}

static int openlibs(lua_State *L) {
	luaL_openlibs(L);
	return 0;
}

static void test_out_of_memory(void) {
	capped c = {0, 24 * 1024};
	lua_State *M = lua_newstate(capped_alloc, &c, luaL_makeseed(NULL));
	TEST_ASSERT_NOT_NULL(M);
	lua_pushcfunction(M, openlibs);
	TEST_ASSERT_EQUAL(LUA_OK, lua_pcall(M, 0, 0, 0));
	TEST_ASSERT_EQUAL(LUA_OK,
	    luaL_loadstring(M, "local t = {} for i = 1, 1e6 do t[i] = i end"));
	TEST_ASSERT_EQUAL(LUA_ERRMEM, lua_pcall(M, 0, 0, 0));
	// The state must still work after the error.
	lua_settop(M, 0);
	TEST_ASSERT_EQUAL(LUA_OK, luaL_dostring(M, "return 1 + 1"));
	TEST_ASSERT_EQUAL(2, lua_tointeger(M, -1));
	lua_close(M);
	TEST_ASSERT_EQUAL(0, c.cur);
}

static void test_string_library(void) {
	eval("return string.format('%d %s %5.1f', 42, 'x', 2.25) .. "
	     "('abc'):rep(2) .. ('hello'):gsub('l', 'L')");
	TEST_ASSERT_EQUAL_STRING("42 x   2.2abcabcheLLo", lua_tostring(L, -1));
}

static void test_table_sort(void) {
	eval("local t = {} for i = 1, 200 do t[i] = (i * 7919) % 211 end "
	     "table.sort(t) for i = 2, #t do assert(t[i-1] <= t[i]) end return #t");
	TEST_ASSERT_EQUAL(200, lua_tointeger(L, -1));
}

// Return the address of a local, which tracks the stack pointer.
static int stack_addr(lua_State *L) {
	volatile char c = 0;
	lua_pushinteger(L, (lua_Integer)(uintptr_t)&c);
	return 1;
}

// Measure C stack use per nested pcall. Lua allows LUAI_MAXCCALLS nested
// C calls, so the task stack needs about that many times this.
static void test_stack_per_c_call(void) {
	lua_register(L, "stack_addr", stack_addr);
	eval("local function nest(n) if n == 0 then return stack_addr() end "
	     "return select(2, pcall(nest, n - 1)) end "
	     "return nest(1) - nest(5)");
	lua_Integer per = lua_tointeger(L, -1) / 4;
	char msg[96];
	snprintf(msg, sizeof msg, "%d bytes per nested pcall, %d for %d levels",
	    (int)per, (int)per * LUAI_MAXCCALLS, LUAI_MAXCCALLS);
	TEST_MESSAGE(msg);
	TEST_ASSERT_TRUE(per > 0);
}

#ifdef ARDUINO
// Deep C nesting must raise an error, not overflow the task stack.
static void test_c_call_limit(void) {
	TEST_ASSERT_EQUAL(16, LUAI_MAXCCALLS);
	eval("local d = 0 local function f() d = d + 1 pcall(f) end f() return d");
	TEST_ASSERT_TRUE(lua_tointeger(L, -1) <= LUAI_MAXCCALLS);
	TEST_ASSERT_NOT_EQUAL(LUA_OK, luaL_dostring(L, "return " "((((((((((((((((((((1))))))))))))))))))))"));
	eval("return ((((((((((1))))))))))");
}
#endif

static void run_all(void) {
	UNITY_BEGIN();
	RUN_TEST(test_version);
	RUN_TEST(test_32bit_numbers);
	RUN_TEST(test_integer_division);
	RUN_TEST(test_tonumber_hex);
	RUN_TEST(test_syntax_error);
	RUN_TEST(test_runtime_error);
	RUN_TEST(test_c_function);
	RUN_TEST(test_coroutine_from_c);
	RUN_TEST(test_global_declarations);
	RUN_TEST(test_readonly_for_variable);
	RUN_TEST(test_gc_modes);
	RUN_TEST(test_out_of_memory);
	RUN_TEST(test_string_library);
	RUN_TEST(test_table_sort);
	RUN_TEST(test_stack_per_c_call);
#ifdef ARDUINO
	RUN_TEST(test_c_call_limit);
#endif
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
