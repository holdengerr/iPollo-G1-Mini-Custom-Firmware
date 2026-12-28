"""Import only the project loader's CRC and offline reference preparation."""
import subprocess
from admin import FIRMWARE
BLOB="cfa1e5053aff918b12fb095ecf1792f71d83794e"

def emit(root):
    src=subprocess.check_output(["git","-C",str(FIRMWARE),"cat-file","blob",BLOB]).decode()
    def portion(start,end):
        a=src.index(start)
        return src[a:src.index(end,a)]
    crc=portion("#define CRC_POLY","\n")+"\n"+portion("static uint32_t get_le32","static int load_file")
    (root/"loader_crc.h").write_text(crc)
    ref=portion("struct fw_map {","struct mcu {")+portion("static int parse_u32","static int write_full")
    ref+=portion("static int load_file","static int mcu_open_bus")
    (root/"loader_reference.h").write_text(ref)
    strict=portion("static int mcu_write_block4_strict","static int mcu_write_block4(")
    (root/"strict_word.h").write_text(strict)
