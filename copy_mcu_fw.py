Import("env")
import shutil, os

def copy_bin(source, target, env):
    src = str(target[0])
    dst = os.path.join(env["PROJECT_DIR"], "mcu_fw.bin")
    shutil.copyfile(src, dst)
    print(f"[POST-BUILD] Copied {src} -> {dst}")

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", copy_bin)