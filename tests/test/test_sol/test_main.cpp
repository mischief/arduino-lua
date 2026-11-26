// sol2 checks, including the parts patched for Lua 5.5.

#include <stdio.h>
#include <stdlib.h>
#include <stdexcept>
#include <string>
#include <unity.h>

#include <sol/sol.hpp>

#ifdef ARDUINO
#include <Arduino.h>
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_function_binding(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base);
	lua.set_function("add", [](int a, int b) { return a + b; });
	int r = lua.script("return add(40, 2)");
	TEST_ASSERT_EQUAL(42, r);
	sol::function f = lua.script("return function(s) return s .. '!' end");
	std::string s = f("hi");
	TEST_ASSERT_EQUAL_STRING("hi!", s.c_str());
}

struct counter {
	int n = 0;
	int bump(int by) { return n += by; }
};

static void test_usertype(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base);
	lua.new_usertype<counter>("counter", "n", &counter::n, "bump", &counter::bump);
	int r = lua.script("local c = counter.new() c:bump(2) c:bump(3) return c.n");
	TEST_ASSERT_EQUAL(5, r);
}

static void test_tables(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base);
	lua["t"] = lua.create_table_with("a", 1, "b", 2);
	lua.script("t.c = t.a + t.b");
	int c = lua["t"]["c"];
	TEST_ASSERT_EQUAL(3, c);
	int sum = 0;
	sol::table t = lua["t"];
	t.for_each([&](sol::object, sol::object v) { sum += v.as<int>(); });
	TEST_ASSERT_EQUAL(6, sum);
}

static void test_protected_error(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base);
	auto r = lua.safe_script("error('boom')", sol::script_pass_on_error);
	TEST_ASSERT_FALSE(r.valid());
	TEST_ASSERT_EQUAL(sol::call_status::runtime, r.status());
	sol::error e = r;
	TEST_ASSERT_NOT_EQUAL(std::string::npos, std::string(e.what()).find("boom"));
	auto s = lua.safe_script("x = = 1", sol::script_pass_on_error);
	TEST_ASSERT_EQUAL(sol::call_status::syntax, s.status());
}

#if defined(__cpp_exceptions)
// sol catches a C++ exception in a bound function and raises a Lua error.
static void test_cxx_exception(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base);
	lua.set_function("fail", []() -> int { throw std::runtime_error("cxx boom"); });
	auto r = lua.safe_script("return fail()", sol::script_pass_on_error);
	TEST_ASSERT_FALSE(r.valid());
	sol::error e = r;
	TEST_ASSERT_NOT_EQUAL(std::string::npos, std::string(e.what()).find("cxx boom"));
	int ok = lua.script("return 1 + 1");
	TEST_ASSERT_EQUAL(2, ok);
}
#endif

static void test_coroutine(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base, sol::lib::coroutine);
	sol::function fn = lua.script("return function() coroutine.yield(1) return 2 end");
	sol::thread th = sol::thread::create(lua);
	sol::coroutine co(th.state(), fn);
	int a = co();
	int b = co();
	TEST_ASSERT_EQUAL(1, a);
	TEST_ASSERT_EQUAL(2, b);
	TEST_ASSERT_EQUAL(sol::call_status::ok, co.status());
}

static size_t allocated;

static void *count_alloc(void *, void *ptr, size_t osize, size_t nsize) {
	if (ptr == NULL)
		osize = 0;
	allocated = allocated - osize + nsize;
	if (nsize == 0) {
		free(ptr);
		return NULL;
	}
	return realloc(ptr, nsize);
}

// sol::state(panic, alloc) calls lua_newstate, which takes a seed in 5.5.
static void test_custom_allocator(void) {
	{
		sol::state lua(sol::default_at_panic, count_alloc);
		lua.open_libraries(sol::lib::base);
		TEST_ASSERT_TRUE(allocated > 0);
		int r = lua.script("return 6 * 7");
		TEST_ASSERT_EQUAL(42, r);
	}
	TEST_ASSERT_EQUAL(0, allocated);
}

static void test_gc_modes(void) {
	sol::state lua;
	TEST_ASSERT_TRUE(lua.supports_gc_mode(sol::gc_mode::generational));
	TEST_ASSERT_EQUAL(sol::gc_mode::incremental, lua.change_gc_mode_generational(20, 100));
	TEST_ASSERT_EQUAL(sol::gc_mode::generational, lua.change_gc_mode_incremental(200, 100, 0));
	lua.collect_garbage();
	TEST_ASSERT_TRUE(lua.is_gc_on());
	lua.stop_gc();
	TEST_ASSERT_FALSE(lua.is_gc_on());
	lua.restart_gc();
	TEST_ASSERT_TRUE(lua.memory_used() > 0);
}

static void report(const char *what, long n) {
	char msg[96];
	snprintf(msg, sizeof msg, "%s: %ld bytes", what, n);
	TEST_MESSAGE(msg);
}

// Lua heap used by sol features, measured with a counting allocator.
static void test_heap_cost(void) {
	{
		sol::state lua(sol::default_at_panic, count_alloc);
		size_t a = allocated;
		lua.open_libraries(sol::lib::base);
		lua.collect_garbage();
		size_t b = allocated;
		lua.set_function("add", [](int x, int y) { return x + y; });
		lua.collect_garbage();
		size_t c = allocated;
		lua.new_usertype<counter>("counter", "n", &counter::n, "bump", &counter::bump);
		lua.collect_garbage();
		size_t d = allocated;
		lua.script("objs = {} for i = 1, 10 do objs[i] = counter.new() end");
		lua.collect_garbage();
		size_t e = allocated;
		lua.script("objs = nil");
		report("sol state", (long)a);
		report("base library", (long)(b - a));
		report("bound function", (long)(c - b));
		report("usertype with 2 members", (long)(d - c));
		report("usertype object (avg of 10)", (long)(e - d) / 10);
	}
	// The same object in the plain C API: a full userdata, no metatable.
	lua_State *L = lua_newstate(count_alloc, NULL, luaL_makeseed(NULL));
	size_t a = allocated;
	report("plain C state", (long)a);
	lua_newuserdatauv(L, sizeof(counter), 0);
	report("plain C userdata object", (long)(allocated - a));
	lua_close(L);
}

// Stack use per Lua -> C++ -> Lua crossing through sol.
static void test_stack_cost(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base);
	lua.set_function("addr", []() {
		volatile char c = 0;
		return (lua_Integer)(uintptr_t)&c;
	});
	lua.set_function("call", [](sol::unsafe_function f, int n) -> lua_Integer { return f(n); });
	lua.set_function("pcall_", [](sol::protected_function f, int n) -> lua_Integer {
		sol::protected_function_result r = f(n);
		return r.valid() ? r.get<lua_Integer>() : 0;
	});
	lua_Integer per = lua.script(
	    "local function nest(n) if n == 0 then return addr() end return call(nest, n - 1) end "
	    "return (nest(1) - nest(5)) // 4");
	report("stack per sol::unsafe_function crossing", (long)per);
	per = lua.script(
	    "local function nest(n) if n == 0 then return addr() end return pcall_(nest, n - 1) end "
	    "return (nest(1) - nest(5)) // 4");
	report("stack per sol::protected_function crossing", (long)per);
	TEST_ASSERT_TRUE(per > 0);
}

static void test_32bit_integers(void) {
	sol::state lua;
	lua.open_libraries(sol::lib::base, sol::lib::math);
	int32_t max = lua.script("return math.maxinteger");
	TEST_ASSERT_EQUAL_INT32(INT32_MAX, max);
}

static void run_all(void) {
	UNITY_BEGIN();
	RUN_TEST(test_function_binding);
	RUN_TEST(test_usertype);
	RUN_TEST(test_tables);
	RUN_TEST(test_protected_error);
#if defined(__cpp_exceptions)
	RUN_TEST(test_cxx_exception);
#endif
	RUN_TEST(test_coroutine);
	RUN_TEST(test_custom_allocator);
	RUN_TEST(test_gc_modes);
	RUN_TEST(test_32bit_integers);
	RUN_TEST(test_heap_cost);
	RUN_TEST(test_stack_cost);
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
