# Licences des composants embarqués

Les fichiers publiés (`radio_reveil.bin`, `bt_modem.bin`) contiennent les composants suivants. Leurs
sources sont dans ce dépôt, à l'étiquette de la version publiée, ou aux adresses indiquées. Ces
fichiers sont mis à disposition **pour un usage personnel, non commercial** : BTstack l'exige.

## Radio (STM32H747)

| Composant | Licence | Texte |
|---|---|---|
| FAAD2, décodeur AAC | GPL, version 2 ou ultérieure. « Code from FAAD2 is copyright (c) Nero AG, www.nero.com » | [`COPYING`](firmware/Middlewares/Third_Party/faad2/COPYING) |
| LVGL (avec tjpgd et lodepng) | MIT | [`LICENCE.txt`](firmware/Middlewares/Third_Party/lvgl/LICENCE.txt) |
| FreeRTOS | MIT | [`LICENSE`](firmware/Middlewares/Third_Party/FreeRTOS/Source/LICENSE) |
| minimp3 | CC0 1.0 | [`LICENSE`](firmware/Middlewares/Third_Party/minimp3/LICENSE) |
| Pilotes HAL et BSP de ST | BSD, 3 clauses | [`LICENSE.txt`](firmware/Drivers/STM32H7xx_HAL_Driver/LICENSE.txt) |
| Bibliothèque USB Host de ST | SLA0044 | [`LICENSE.txt`](firmware/Middlewares/ST/STM32_USB_Host_Library/LICENSE.txt) |
| CMSIS | Apache 2.0 | en tête des fichiers de [`Include`](firmware/Drivers/CMSIS/Include) |
| Polices Montserrat et Font Awesome 5 | SIL Open Font License 1.1 | https://openfontlicense.org |

## Module (ESP32)

| Composant | Licence | Sources |
|---|---|---|
| ESP-IDF 5.5.6 (avec mbedTLS, lwIP, FreeRTOS, cJSON) | Apache 2.0, BSD, MIT | https://github.com/espressif/esp-idf |
| BTstack | non commerciale, ci-dessous | https://github.com/bluekitchen/btstack |

### BTstack

Copyright (C) 2009 BlueKitchen GmbH. All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted
provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and
   the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions
   and the following disclaimer in the documentation and/or other materials provided with the
   distribution.
3. Neither the name of the copyright holders nor the names of contributors may be used to endorse or
   promote products derived from this software without specific prior written permission.
4. Any redistribution, use, or modification is done solely for personal benefit and not for any
   commercial purpose or for monetary gain.

THIS SOFTWARE IS PROVIDED BY BLUEKITCHEN GMBH AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL BLUEKITCHEN GMBH OR CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF
ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
