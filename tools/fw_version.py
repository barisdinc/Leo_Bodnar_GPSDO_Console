# PlatformIO pre-build script: stamps the firmware with the build time, so the
# web page shows which build is running. Defined fresh on every build.
Import("env")
import datetime

stamp = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
env.Append(CPPDEFINES=[("FW_BUILD", '\\"%s\\"' % stamp)])
