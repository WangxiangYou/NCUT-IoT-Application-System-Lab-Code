import os
import sys
import rtconfig
import esptool
from esptool.bin_image import ELFFile, ImageSegment, LoadFirmwareImage
from esptool.targets import CHIP_DEFS, CHIP_LIST, ROM_LIST

def elf2image(target, source, env):
    print("Creating esp32c6 image via local esptool main...")
    
    # 直接调用本地 4.6.2 版本的 esptool 主函数
    # 官方命令行逻辑会自动处理 VMA/LMA 映射、段合并和 SHA256，不会触发底层 API 的报错
    esptool.main([
        "--chip", "esp32c6",
        "elf2image",
        "--flash_size", "4MB",
        "--flash_mode", "dio",
        "--flash_freq", "80m",
        "-o", "rtthread.bin",
        "rtthread.elf"
    ])
    print("Successfully created esp32c6 image.")

if os.getenv('RTT_ROOT'):
    RTT_ROOT = os.getenv('RTT_ROOT')
else:
    RTT_ROOT = os.path.join(os.getcwd(), '..', '..')

sys.path = sys.path + [os.path.join(RTT_ROOT, 'tools')]
from building import *

TARGET = 'rtthread.' + rtconfig.TARGET_EXT

DefaultEnvironment(tools=[])
env = Environment(tools = ['mingw'],
    AS   = rtconfig.AS, ASFLAGS = rtconfig.AFLAGS,
    CC   = rtconfig.CC, CFLAGS = rtconfig.CFLAGS,
    CXX  = rtconfig.CXX, CXXFLAGS = rtconfig.CXXFLAGS,
    AR   = rtconfig.AR, ARFLAGS = '-rc',
    LINK = rtconfig.LINK, LINKFLAGS = rtconfig.LFLAGS)
env.PrependENVPath('PATH', rtconfig.EXEC_PATH)
env['ASCOM'] = env['ASPPCOM']

Export('RTT_ROOT')
Export('rtconfig')

# prepare building environment
objs = PrepareBuilding(env, RTT_ROOT, remove_components = ['libc'])

# make a building
DoBuilding(TARGET, objs)

# 添加构建后的钩子函数
env.AddPostAction(TARGET, elf2image)
