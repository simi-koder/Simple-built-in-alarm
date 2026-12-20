# IMP-projekt: S06 - Jednoduchý vstavaný alarm

<b>Autor</b>:  Šimon Čorej (xcorejs00)<br>
<b>Dátum</b>:  18.12.2026


## POPIS

Alarm na doske FITkit3 (MCU Kinetis K60 MK60DN512VMD10).
Ovládanie cez maticovú membránovú klávesnicu 4x4 (port A), stav sa
signalizuje RGB LED (PTA9/10/11), výpis/komunikácia cez UART5.

Stavy alarmu: IDLE -> LOCKING -> LOCKED -> UNLOCKING -> IDLE / TRIGGERED.

![Stavový automat alarmu](fig/state_machine_alarm.png)

![Stavov7 automat LED](fig/state_machine_led.png)

## PROSTREDIE
 - HW:
    - FITkit3, MCU MK60DN512VMD10 (Cortex-M4)
    - membránová klávesnica 4x4
    - RFID modul RC-522 (čítačka + karta + čip)
    - modul SB00312A s PIR senzorom
    - modul s RGB LED
    - piezobzučiak na doske FITkit3 (PTA4)
    - nepájivé kontaktné pole (BreadBoard)
 - IDE:         VS Code + MCUXpresso for VS Code v26.9.44
 - Prekladač:   Arm GNU Toolchain 14.2.rel1 (arm-none-eabi-gcc), newlib-nano
 - Zostavenie:  CMake + Ninja
 - Debug:       PEmicro (OpenSDA na FITkit3)
 - OS:          Windows 11


## ZOSTAVENIE
#### VS Code + MCUXpresso for VS Code
  - Cez MCUXpresso Installer nainštalovať Arm GNU Toolchain, CMake, Ninja a PEmicro debug server.
  - Otvoriť adresár src/ (MCUXpresso -> Import Project).
  - Zostaviť:  
        cmake --preset debug
        cmake --build --preset debug
  
    Výstup: build/debug/MK60D10_Project.axf (+ .bin, .hex)
    
  - Pripojiť FITkit3 cez USB

#### MCUXpresso IDE (bez CMake)
  - New C/C++ Project -> MK60DN512VMD10, bez ďalších SDK komponentov.
  - Nahradiť vygenerovaný hlavný .c súbor súborom src/main.c.
  - Build a Debug (sonda PEmicro).


## ZAPOJENIE
#### Klávesnica 4x4:  
 - riadky: <br>
    - PTA24, PTA26, PTA27, PTA7
 - stĺpce: <br>
   - PTA25, PTA28, PTA29, PTA6

#### RGB LED:
 - PTA9 (R), PTA10 (G), PTA11 (B) <br>
#### PIR modul:
 - PTE28

#### RFID čítačka: 
    SDA   ->    MCU_SPI2_CS1
    SCK   ->    MCU_SPI2_CLK
    MOSI  ->    MCU_SPI2_MOSI
    MISO  ->    MCU_SPI2_MISO
    IRQ   ->    --
    GND   ->    GND
    RST   ->    3.3 V
    3.3   ->    3.3 V

#### UART5:
 - 115 200 br, 8 bits, no parity

![Ukážkové zapojenie](fig/wiring.png)

## OVLÁDANIE
1. Priložiť čip / kartu
2. Zadať kód
3. 10s odpočet do zastráženia (bliká žlté svetlo a pípa každú sekundu)
4. Alarm zastrážený an začiatku pípne rýchlo dva krát, periodicky každé 4s bliká na červeno
5. Pohyb, stlačenie klávesnice alebo priloženie karty vyvolá odomykanie
6. 10s odpočet na odomknutie (rýchle tiché blikanie na červeno) 3 pokusy
7. Po úspechu 2x pípnutie a zelené bliknutie
8. Pri spustenom alarme (rapídne blikanie a pípanie) priložiť kartu a krok 5.




