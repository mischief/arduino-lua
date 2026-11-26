#include "suite.h"

#include <lua.hpp>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const suite_files[] = {
	"main.lua", "gc.lua", "db.lua", "calls.lua", "strings.lua",
	"literals.lua", "tpack.lua", "attrib.lua", "gengc.lua", "locals.lua",
	"constructs.lua", "code.lua", "big.lua", "cstack.lua", "nextvar.lua",
	"pm.lua", "utf8.lua", "api.lua", "memerr.lua", "events.lua",
	"vararg.lua", "closure.lua", "coroutine.lua", "goto.lua", "errors.lua",
	"math.lua", "sort.lua", "bitwise.lua", "verybig.lua", "files.lua",
};
const size_t suite_nfiles = sizeof(suite_files) / sizeof(suite_files[0]);

namespace {

struct heap {
	size_t cur, peak, limit;
	void (*idle)(void);
};

void *alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
	heap *h = static_cast<heap *>(ud);
	if (h->idle != NULL)
		h->idle();
	if (ptr == NULL)
		osize = 0;  // osize holds the object type
	if (nsize == 0) {
		free(ptr);
		h->cur -= osize;
		return NULL;
	}
	if (h->limit && nsize > osize && h->cur - osize + nsize > h->limit)
		return NULL;
	void *p = realloc(ptr, nsize);
	if (p == NULL)
		return NULL;
	h->cur = h->cur - osize + nsize;
	if (h->cur > h->peak)
		h->peak = h->cur;
	return p;
}

struct warnstate {
	const suite_io *io;
	bool on;
	bool cont;
};

void warnf(void *ud, const char *msg, int tocont) {
	warnstate *w = static_cast<warnstate *>(ud);
	if (!w->cont && !tocont && msg[0] == '@') {
		if (strcmp(msg, "@on") == 0)
			w->on = true;
		else if (strcmp(msg, "@off") == 0)
			w->on = false;
		return;
	}
	if (w->on) {
		if (!w->cont)
			w->io->write("Lua warning: ", 13);
		w->io->write(msg, strlen(msg));
		if (!tocont)
			w->io->write("\n", 1);
	}
	w->cont = tocont;
}

// The io hooks live in the state's extra space, so the replaced library
// functions have no upvalues, like the originals.
const suite_io *getio(lua_State *L) {
	return *static_cast<const suite_io **>(lua_getextraspace(L));
}

struct reader {
	const suite_io *io;
	void *h;
	bool first;
	char buf[256];
};

// Like luaL_loadfilex, skip a first line that starts with '#', but keep
// its newline so line numbers stay correct.
const char *readchunk(lua_State *, void *ud, size_t *sz) {
	reader *r = static_cast<reader *>(ud);
	*sz = r->io->read(r->h, r->buf, sizeof r->buf);
	if (*sz == 0)
		return NULL;
	if (r->first) {
		r->first = false;
		if (r->buf[0] == '#') {
			size_t i = 0;
			for (;;) {
				while (i < *sz && r->buf[i] != '\n')
					i++;
				if (i < *sz)
					break;
				*sz = r->io->read(r->h, r->buf, sizeof r->buf);
				if (*sz == 0)
					return NULL;
				i = 0;
			}
			*sz -= i;
			return r->buf + i;
		}
	}
	return r->buf;
}

int loadio(lua_State *L, const suite_io *io, const char *name, const char *mode) {
	void *h = io->open(name);
	if (h == NULL) {
		lua_pushfstring(L, "cannot open %s", name);
		return LUA_ERRFILE;
	}
	reader r;
	r.io = io;
	r.h = h;
	r.first = true;
	lua_pushfstring(L, "@%s", name);
	int st = lua_load(L, readchunk, &r, lua_tostring(L, -1), mode);
	lua_remove(L, -2);
	io->close(h);
	return st;
}

int l_loadfile(lua_State *L) {
	const char *name = luaL_checkstring(L, 1);
	const char *mode = luaL_optstring(L, 2, NULL);
	bool env = !lua_isnone(L, 3);
	if (loadio(L, getio(L), name, mode) != LUA_OK) {
		lua_pushnil(L);
		lua_insert(L, -2);
		return 2;
	}
	if (env) {
		lua_pushvalue(L, 3);
		if (!lua_setupvalue(L, -2, 1))
			lua_pop(L, 1);
	}
	return 1;
}

int dofilecont(lua_State *L, int, lua_KContext) {
	return lua_gettop(L) - 1;
}

int l_dofile(lua_State *L) {
	const char *name = luaL_checkstring(L, 1);
	lua_settop(L, 1);
	if (loadio(L, getio(L), name, NULL) != LUA_OK)
		return lua_error(L);
	lua_callk(L, 0, LUA_MULTRET, 0, dofilecont);
	return dofilecont(L, 0, 0);
}

int l_print(lua_State *L) {
	const suite_io *io = getio(L);
	int n = lua_gettop(L);
	for (int i = 1; i <= n; i++) {
		size_t len;
		const char *s = luaL_tolstring(L, i, &len);
		if (i > 1)
			io->write("\t", 1);
		io->write(s, len);
		lua_pop(L, 1);
	}
	io->write("\n", 1);
	return 0;
}

int l_write(lua_State *L) {
	const suite_io *io = getio(L);
	int n = lua_gettop(L);
	for (int i = 1; i <= n; i++) {
		size_t len;
		const char *s = luaL_checklstring(L, i, &len);
		io->write(s, len);
	}
	lua_getglobal(L, "io");
	lua_getfield(L, -1, "stdout");
	return 1;
}

// Replacement for the Lua file searcher. It follows package.path, but
// opens files through suite_io.
int l_searcher(lua_State *L) {
	const suite_io *io = getio(L);
	const char *name = luaL_checkstring(L, 1);
	name = luaL_gsub(L, name, ".", "/");
	lua_getglobal(L, "package");
	lua_getfield(L, -1, "path");
	const char *path = lua_tostring(L, -1);
	if (path == NULL)
		return luaL_error(L, "'package.path' must be a string");
	luaL_Buffer msg;
	luaL_buffinit(L, &msg);
	while (*path) {
		const char *end = strchr(path, ';');
		if (end == NULL)
			end = path + strlen(path);
		lua_pushlstring(L, path, end - path);
		const char *file = luaL_gsub(L, lua_tostring(L, -1), "?", name);
		void *h = io->open(file);
		if (h != NULL) {
			io->close(h);
			if (loadio(L, io, file, NULL) != LUA_OK)
				return luaL_error(L, "error loading module '%s' from file '%s':\n\t%s",
				    lua_tostring(L, 1), file, lua_tostring(L, -1));
			lua_pushstring(L, file);
			return 2;
		}
		lua_pushfstring(L, "%sno file '%s'", luaL_bufflen(&msg) ? "\n\t" : "", file);
		lua_remove(L, -2);
		lua_remove(L, -2);
		luaL_addvalue(&msg);
		path = *end ? end + 1 : end;
	}
	luaL_pushresult(&msg);
	return 1;
}

void setup(lua_State *L) {
	luaL_openlibs(L);

	lua_pushboolean(L, 1);
	lua_setglobal(L, "_soft");
	lua_pushboolean(L, 1);
	lua_setglobal(L, "_port");
	lua_pushboolean(L, 1);
	lua_setglobal(L, "_nomsg");
	lua_newtable(L);
	lua_setglobal(L, "ARG");
	lua_pushnil(L);
	lua_setglobal(L, "debug");

	lua_pushcfunction(L, l_loadfile);
	lua_setglobal(L, "loadfile");
	lua_pushcfunction(L, l_dofile);
	lua_setglobal(L, "dofile");
	lua_pushcfunction(L, l_print);
	lua_setglobal(L, "print");

	lua_getglobal(L, "io");
	lua_pushcfunction(L, l_write);
	lua_setfield(L, -2, "write");
	lua_pop(L, 1);

	lua_getglobal(L, "package");
	lua_pushstring(L, "?.lua");
	lua_setfield(L, -2, "path");
	lua_getfield(L, -1, "searchers");
	lua_pushcfunction(L, l_searcher);
	lua_rawseti(L, -2, 2);
	lua_pop(L, 2);

	if (luaL_dostring(L, "function Message(m) if not _nomsg then print(m) end end") != LUA_OK)
		lua_error(L);
}

// Set up the state and run the file named by argument 1. Runs in
// protected mode, so an allocation failure in setup is also caught.
int l_run(lua_State *L) {
	const suite_io *io = getio(L);
	const char *file = luaL_checkstring(L, 1);
	setup(L);
	if (loadio(L, io, file, NULL) != LUA_OK)
		return lua_error(L);
	lua_call(L, 0, 0);
	return 0;
}

int msgh(lua_State *L) {
	const char *msg = lua_tostring(L, 1);
	if (msg == NULL)
		msg = lua_pushfstring(L, "(error object is a %s value)", luaL_typename(L, 1));
	luaL_traceback(L, L, msg, 1);
	return 1;
}

}  // namespace

bool suite_run(const suite_io *io, const char *file, size_t limit, suite_result *r) {
	heap h = {0, 0, limit, io->idle};
	warnstate w = {io, false, false};
	unsigned long t0 = io->millis();

	memset(r, 0, sizeof *r);
	lua_State *L = lua_newstate(alloc, &h, luaL_makeseed(NULL));
	if (L == NULL) {
		snprintf(r->msg, sizeof r->msg, "cannot create state");
		return false;
	}
	lua_setwarnf(L, warnf, &w);

	lua_pushcfunction(L, msgh);
	*static_cast<const suite_io **>(lua_getextraspace(L)) = io;
	lua_pushcfunction(L, l_run);
	lua_pushstring(L, file);
	if (lua_pcall(L, 1, 0, 1) == LUA_OK) {
		r->ok = true;
	} else {
		const char *msg = lua_tostring(L, -1);
		snprintf(r->msg, sizeof r->msg, "%s", msg ? msg : "(no message)");
	}
	lua_close(L);
	r->peak = h.peak;
	r->ms = io->millis() - t0;
	return r->ok;
}
