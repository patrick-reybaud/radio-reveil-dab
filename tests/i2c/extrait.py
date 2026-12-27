"""Extrait du vrai pilote de ST (stm32h7xx_hal_i2c.c) les fonctions dont se servent le tactile et le codec, et de
l'en-tête du processeur les bits des registres. Le reste du pilote (DMA, interruptions) ne se compile pas sur Mac."""
import re, sys
src, hdr, ent, sortie = sys.argv[1:5]
s = open(src, encoding="utf-8", errors="replace").read()
FONCTIONS = ["I2C_Flush_TXDR", "I2C_IsErrorOccurred", "I2C_WaitOnFlagUntilTimeout", "I2C_WaitOnTXISFlagUntilTimeout",
             "I2C_WaitOnSTOPFlagUntilTimeout", "I2C_TransferConfig", "I2C_RequestMemoryWrite",
             "I2C_RequestMemoryRead", "HAL_I2C_Mem_Write", "HAL_I2C_Mem_Read"]
out = ["/* extrait par extrait.py : ne pas modifier */"]
for f in FONCTIONS:
    m = re.search(r"^(?:static )?(?:void|HAL_StatusTypeDef) " + f + r"\([^;{]*\)\s*\n\{.*?^\}", s, re.S | re.M)
    if not m:
        sys.exit("fonction introuvable : " + f)
    out.append(m.group(0))
open(sortie + "/hal_i2c_extrait.inc", "w").write("\n\n".join(out) + "\n")


def lignes(f):      # sans commentaires, chaque macro sur une seule ligne
    t = open(f, encoding="utf-8", errors="replace").read()
    return re.sub(r"[ \t]*\\\n\s*", " ", re.sub(r"/\*.*?\*/", "", t, flags=re.S)).split("\n")


garde = [l for l in lignes(hdr) if re.match(r"#define\s+(GPIO_MODER_MODER?1[23]\w*|RCC_APB4ENR_\w+|I2C_\w+)\s", l)]
garde += [l for l in lignes(ent) if re.match(r"#define\s+(I2C_|HAL_I2C_ERROR|__HAL_I2C_(GET|CLEAR)_FLAG)", l)]
garde += [l for l in lignes(src) if re.match(r"#define\s+(I2C_TIMEOUT_\w+|MAX_NBYTE_SIZE)\s", l)]
open(sortie + "/bits.h", "w").write("\n".join(garde) + "\n")
