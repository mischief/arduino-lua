# ESP8266: put Lua's read-only data in flash instead of DRAM.
#
# Flash on the ESP8266 accepts only aligned 32-bit loads. -mforce-l32 makes
# gcc read bytes and halfwords with l32i, so Lua can read data in flash.
# The .rodata sections in liblua.a get the name .irom.text.*, which the
# core's linker script puts in flash, as it does for PROGMEM.

import glob
import os
import subprocess

Import("env")

if env.subst("$PIOPLATFORM") == "espressif8266":
    luasrc = os.path.realpath(os.path.join(env.subst("$PROJECT_DIR"), "..", "src"))

    def middleware(env, node):
        path = os.path.realpath(node.srcnode().get_abspath())
        if os.path.dirname(path) != luasrc:
            return node
        return env.Object(node, CCFLAGS=env["CCFLAGS"] + ["-mforce-l32"])

    env.AddBuildMiddleware(middleware)

    def rodata_to_flash(target, source, env):
        prefix = env.subst("$CC")[:-len("gcc")]
        for lib in glob.glob(env.subst("$BUILD_DIR/lib*/liblua.a")):
            out = subprocess.check_output([prefix + "objdump", "-h", lib],
                text=True, env=env["ENV"])
            names = set()
            for line in out.splitlines():
                f = line.split()
                if len(f) > 1 and f[0].isdigit() and f[1].startswith(".rodata"):
                    names.add(f[1])
            args = []
            for n in sorted(names):
                args += ["--rename-section", "%s=.irom.text%s" % (n, n[len(".rodata"):])]
            if args:
                subprocess.check_call([prefix + "objcopy"] + args + [lib], env=env["ENV"])

    env.AddPreAction("$BUILD_DIR/${PROGNAME}.elf", rodata_to_flash)
