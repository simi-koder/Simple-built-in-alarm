/*
 * Copyright 2016-2026 NXP
 * All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

/**
 * @file    main.c
 * @author 	Šimon Čorej, (xcorejs00)
 * @brief   Application entry point.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "board.h"
#include "peripherals.h"
#include "pin_mux.h"
#include "clock_config.h"
#include "MK60D10.h"

/*	Definitions for LED colors  */

/*	PTA9  */
#define RED  (1u << 9)
/*	PTA10  */
#define GREEN (1u << 10)
/*	PTA11  */
#define BLUE (1u << 11)
/* 	Sets all LED colors - for clearing  */
#define LED_ALL  (RED | GREEN | BLUE)

/* 	Masks all PTAx for membrane keypad rows  */
#define ROW_MASK ((1u << 24) | (1u << 26) | (1u << 27) | (1u << 7))
/* 	Masks all PTAx for membrane keypad columns  */
#define COL_MASK ((1u << 25) | (1u << 28) | (1u << 29) | (1u << 6))

/* 	Defines all row PTAx for membrane keypad  */
static const uint8_t row_pins[4] = { 24, 26, 27, 7 };
/* 	Defines all column PTAx for membrane keypad  */
static const uint8_t col_pins[4] = { 25, 28, 29, 6 };
/* 	Maps all characters of membrane keypad in a 4x4 matrix  */
static const uint8_t char_map[4][4] = {
/*        25   28   29   6  */
/* 24 */ {'1', '2', '3', 'A'},
/* 26 */ {'4', '5', '6', 'B'},
/* 27 */ {'7', '8', '9', 'C'},
/*  7 */ {'*', '0', '#', 'D'},
};


/** 
 * 	Alarm states
 * 	
 * 	Defines current state of alarm 	 
 * 	  |----<----|        |----<------|
 * 	IDLE -> LOCKING -> LOCKED -> UNLOCKING -> IDLE
 */
enum A_STATE { IDLE, LOCKING, UNLOCKING, LOCKED, TRIGGERED };

/**
 * 	Blink states
 * 
 * 	Defines the state of LED, used to determine speed of blinking
 * 
 * 	B_IDLE, B_LOCKING, B_UNLOCKING, B_LOCKED, B_TRIGGERED
 */
enum B_MODE { B_IDLE, B_LOCKING, B_UNLOCKING, B_LOCKED, B_TRIGGERED };

/*	Current alarm state, default IDLE 	*/
volatile enum A_STATE ALARM_STATE = IDLE;

/*	Current blink mode, default B_IDLE	*/
volatile enum B_MODE BLINK_MODE = B_IDLE;

/*	Code for locking and unlocking	*/
uint8_t code[4] = { '4', '3', '5', '1' };

/*	Input from membrane keypad	*/
volatile uint8_t input[16] = {0};
/*	Current length of input	 */
volatile uint8_t input_idx = 0;


/*	Definition of system clock	*/

/*	Max microseconds of system clock  */
#define SYSTICK_MAX_US 100000UL

/**
 * @brief Initializes system clock
 */
static void systick_init(void) {
    SysTick->CTRL = 0;
    SysTick->LOAD = 0x00FFFFFFUL;
    SysTick->VAL  = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

/**
 * @brief Waits for given microseconds
 * 
 * @param us number of microseconds
 */
static void delay_us(uint32_t us) {
    if (!us) return;
    if (us > SYSTICK_MAX_US) us = SYSTICK_MAX_US;
    uint32_t total = (uint32_t)(((uint64_t)SystemCoreClock * us) / 1000000ULL);
    uint32_t prev = SysTick->VAL, elapsed = 0;
    while (elapsed < total) {
        uint32_t now = SysTick->VAL;
        elapsed += (prev - now) & 0x00FFFFFFUL;
        prev = now;
    }
}

/**
 * @brief Waits for given number of miliseconds
 * 
 * @param ms number of miliseconds
 */
static void delay_ms(uint32_t ms) {
    while (ms >= 100) { delay_us(100000UL); ms -= 100; }
    if (ms) delay_us(ms * 1000UL);
}

/**
 * @brief Send a signle char through UART5
 * 
 * @param ch character to send
 */
static void uart_send_char(char ch)
{
    while (!(UART5->S1 & UART_S1_TDRE_MASK)) { }
    UART5->D = (uint8_t)ch;
}

/**
 * @brief Send string of characters through UART5
 * 
 * @param str constant string of chars to send
 */
static void uart_send_str(const char *str)
{
    while (*str) { uart_send_char(*str++); }
}

/**
 * @brief Send literal hex character through UART5 i.e: 0x0A, 0xFF
 * 
 * @param ch hex character to send
 */
/** static void uart_send_hex(uint8_t ch){
 *	uint8_t top_half = (ch >> 4);
 *	uint8_t lower_half =(ch & 0x0F);
 *
 *	if (top_half <= 9) top_half += '0';
 *	else if (top_half <= 15) top_half += ('A' - 10);
 *	if (lower_half <= 9) lower_half += '0';
 *	else if (lower_half <= 15) lower_half += ('A' - 10);
 *
 *	uart_send_char(top_half);
 *	uart_send_char(lower_half);
 * }
 */

/**
 * @brief Send a newline character through UART5
 * 
 */
static void uart_newline(void)
{
    uart_send_char('\r');
    uart_send_char('\n');
}

/**
 * @brief Sends a number < 100 through UART5
 * 
 * @param num number lower than 100 to be sent
 */
static void uart_send_num(uint32_t num){
	if (num > 1000){
		uart_send_char('0');
		uart_send_char(' ');
		return;
	}

	if (num >= 10) {
		uint32_t top = num / 10;
		uint32_t bottom = num % 10;
		uart_send_char('0' + (char)top);
		uart_send_char('0' + (char)bottom);
		uart_send_char(' ');
		return;
	}

	uart_send_char('0' + num);
	uart_send_char(' ');
}

/**
 * @brief Transfer of one byte through SPI2
 * 
 * @param ch byte to send
 * @param last_in_trans indicator if byte is last in transaction
 */
static uint8_t rfid_comm(uint8_t ch, bool last_in_trans){

	DSPI2->SR = SPI_SR_RFDF(1) | SPI_SR_TCF(1);

	DSPI2->PUSHR = SPI_PUSHR_TXDATA(ch) | SPI_PUSHR_PCS(2) |
				SPI_PUSHR_CTAS(0) | SPI_PUSHR_CONT(!last_in_trans);

	uint16_t inf_loop_count = 0;
	while (!(DSPI2->SR & SPI_SR_RFDF_MASK)) {
		inf_loop_count++;

		if (inf_loop_count >= 10000){
			uart_send_str("RFID COMM STUCK IN LOOP...");
			uart_newline();
			return 0xFF;
		}
	}

	uint8_t out = (uint8_t)DSPI2->POPR;

	DSPI2->SR = SPI_SR_RFDF(1) | SPI_SR_TCF(1);

	return out;
}

/**
 * @brief Reads byte from RFID module MOSI
 * 
 * @param reg Address byte
 */
static uint8_t read_rfid_reg(uint8_t reg){
	/**
	 * reg:
 	 *		7	6	5	4	3	2 	1	0
 	 * 	 [ r/w	------- addr --------   0 ]
	 */
	uint8_t addr = ((reg << 1) & 0x7E) | 0x80;
	(void)rfid_comm(addr, false);

	return rfid_comm(0x00, true);
}

/**
 * @brief Writes byte to RFID module MISO
 * 
 * @param reg Address byte
 * @param value byte to write
 */
static void write_rfid_reg(uint8_t reg, uint8_t value){
	/**
	 * reg:
 	 *		7	6	5	4	3	2 	1	0
 	 * 	 [ r/w	------- addr --------   0 ]
	 */
	uint8_t addr = ((reg << 1) & 0x7E);
	(void)rfid_comm(addr, false);

	(void)rfid_comm(value, true);
}

/**
 * @brief Sets given bits of register for RFID module
 * 
 * @param reg Address byte
 * @param mask 1 to set (OR)
 */
static void set_rfid_bits(uint8_t reg, uint8_t mask){
	write_rfid_reg(reg, (read_rfid_reg(reg) | mask));
}

/**
 * @brief Clears given bits of register for RFID module
 * 
 * @param reg Address byte
 * @param mask 1 to clear (AND)
 */
static void clear_rfid_bits(uint8_t reg, uint8_t mask){
	write_rfid_reg(reg, (read_rfid_reg(reg) & ~mask));
}

/**
 * @brief Sends a frame to the card and reads the answer
 *
 * @param bytes bytes to send to the card
 * @param n number of bytes to send
 * @param n_bit valid bits in the last byte (0 = all 8)
 * @param out buffer for received bytes
 * @param out_size size of out
 * @return number of received bytes, 0 = no card / timeout / error
 */
static uint8_t rfid_card(const uint8_t * bytes, uint8_t n, uint8_t n_bit, uint8_t * out,
						uint8_t out_size){
	
	/* 	Stop any running command  */
	write_rfid_reg(0x01, 0x00);
	/* 	Clear all interrupt flags  */
	write_rfid_reg(0x04, 0x7F);
	/* 	Empties FIFO */
	set_rfid_bits(0x0A, 0x80);
	
	/* 	Write n bytes into FIFO to send  */
	for (int i = 0; i < n; i++){
		write_rfid_reg(0x09, bytes[i]);
	}

	/* 	Bits of last byte, 0 is whole byte  */
	write_rfid_reg(0x0D, n_bit);
	/* 	Send FIFO, then receive  */
	write_rfid_reg(0x01, 0x0C);
	/*  Start transmission  */
	set_rfid_bits(0x0D, 0x80);

	uint16_t inf_loop_cap = 0;
	uint8_t card_resp = read_rfid_reg(0x04);
	while (1) {
		inf_loop_cap++;

		if ((card_resp & 0x30) != 0) break;		/* answer received  */
		if ((card_resp & 0x01) != 0) return 0;	/* timeout  */

		/* 	Infinite loop cap */
		if (inf_loop_cap >= 1500){
			uart_send_str("RFID CARD INF LOOP...");
			uart_newline();
			return 0;
		}

		card_resp = read_rfid_reg(0x04);
	}

	/* 	End transmission  */
	clear_rfid_bits(0x0D, 0x80);

	/* 	Check for errors  */
	/* 	BufferOvfl | CollErr | ParityErr | ProtocolErr  */
	if ((read_rfid_reg(0x06) & 0x1B) != 0){
		uart_send_str("RFID CARD ERROR...");
		uart_newline();
		return 0;
	}

	/* 	Read number of received bytes  */
	uint8_t recv_n_bytes = (read_rfid_reg(0x0A) & 0x7F);
	if (recv_n_bytes > out_size) recv_n_bytes = out_size;

	/* 	Write received bytes to out buffer  */
	for (int i = 0; i < recv_n_bytes; i++){
		out[i] = read_rfid_reg(0x09);
	}

	return recv_n_bytes;
}

/**
 * @brief Configures clocks and ports for all connected parts
 * 
 * Buzzer, LED, membrane keypad, RFID module, PIR module
 *
 */
void pins_init(){
	SIM->SCGC5 |= SIM_SCGC5_PORTA_MASK | SIM_SCGC5_PORTE_MASK | SIM_SCGC5_PORTD_MASK;
	SIM->SCGC3 |= SIM_SCGC3_SPI2_MASK;     /*	SPI2 clock   */

	/* 	 Buzzer - PTA4 */
	PORTA->PCR[4] = PORT_PCR_MUX(1);
	PTA->PDDR |= (1u << 4);
	PTA->PCOR = (1u << 4);

	/* 	LED - PORTA, PINS: 24, 26, 28, (PTA10, PTA11, PTA9)  */
	for (int i = 9; i <= 11; i++){
		PORTA->PCR[i] = PORT_PCR_MUX(1);
	}
	PTA->PDDR |= LED_ALL;

	/*	Membrane keypad */
	/* 	ROWS: PORTA, PINS: 39, 37, 35, 27, (PTA24, PTA26, PTA27, PTA7)  */
	for (int r = 0; r < 4; r++) {
		PORTA->PCR[row_pins[r]] = PORT_PCR_MUX(1);
	}
	PTA->PCOR = ROW_MASK;
	PTA->PDDR |= ROW_MASK;

	/* 	COLS: PORTA, PINS: 40, 38, 36, 26, (PTA25, PTA28, PTA29, PTA6)  */
	for (int c = 0; c < 4; c++) {
		PORTA->PCR[col_pins[c]] = PORT_PCR_MUX(1) | PORT_PCR_PE_MASK | PORT_PCR_PS_MASK
								| PORT_PCR_IRQC(0xA) | PORT_PCR_ISF_MASK;
	}
	PTA->PDDR &= ~COL_MASK;

	/* 	RFID module  */
	/* 	PORTD:  */
	/* 	SDA 	-> MCU_SPI2_CS1 (pin 21)  */
	/* 	SCK 	-> MCU_SPI2_CLK (pin 19)  */
	/* 	MOSI	-> MCU_SPI2_MOSI (pin 20)  */
	/* 	MISO 	-> MCU_SPI2_MISO (pin 22)  */
	/* 	IRQ 	-> -- (pin --)  */
	/* 	GND 	-> GND (pin 49)  */
	/* 	RST 	-> 3.3 (pin 1)  */
	/* 	3.3 	-> 3.3V (pin 3)  */
	for (int i = 0; i < 4; i++){
		PORTD->PCR[12 + i] = PORT_PCR_MUX(2);
	}

	/* 	Set MCU as master, RFID slave */
	DSPI2->MCR |= SPI_MCR_MSTR(1) | SPI_MCR_PCSIS(2);

	/* 	Clear I/O FIFO */
	DSPI2->MCR |= (SPI_MCR_CLR_TXF(1) | SPI_MCR_CLR_RXF(1));

	/* 	Turn on DSPI */
	DSPI2->MCR &= ~SPI_MCR_MDIS_MASK;

	/* 	Transmission params */
	/* 				frame size = 8b			clock to 0		data read on leading edge */
	DSPI2->CTAR[0] = SPI_CTAR_FMSZ(7) | SPI_CTAR_CPOL(0) | SPI_CTAR_CPHA(0) | 
					SPI_CTAR_LSBFE(0) | SPI_CTAR_PBR(0) | SPI_CTAR_BR(3);
	/* 					MSB first		pre-baud rate /2	baud rate /8 */

	/* 	Start DSPI and transmission */
	DSPI2->MCR &= ~SPI_MCR_HALT_MASK;

	/*  Motion sensor - PTE28, PIN 34 */
	PORTE->PCR[28] = PORT_PCR_MUX(1) | PORT_PCR_IRQC(0x9) | PORT_PCR_ISF_MASK;
	PTE->PDDR &= ~(1u << 28);

	NVIC_ClearPendingIRQ(PORTA_IRQn);

	NVIC_ClearPendingIRQ(PORTE_IRQn);
	NVIC_EnableIRQ(PORTE_IRQn);
}

/**
 * @brief Initializes UART5. Baud rate 115 200, 8 data bits, 1 stop bit, no parity
 * 
 */
static void uart5_init(void)
{
    SIM->SCGC1 |= SIM_SCGC1_UART5_MASK; /* 	Start UART5 clock  */
	SIM->SCGC5 |= SIM_SCGC5_PORTE_MASK;	/* 	Start PORTE clock  */

    PORTE->PCR[8] = PORT_PCR_MUX(3);	/* 	TX  */
    PORTE->PCR[9] = PORT_PCR_MUX(3);	/* 	RX  */

    UART5->C2 &= (uint8_t)~(UART_C2_TE_MASK | UART_C2_RE_MASK);	/* 	Turn off  */
    UART5->BDH = 0x00;
    UART5->BDL = 11;				/* 	Bus 20,97 MHz -> ~115 228 Bd  */
    UART5->C4  = UART_C4_BRFA(12);	/* 	Baud rate factor  */
    UART5->C1  = 0x00;				/* 	8 data bits, no parity  */
    UART5->C3  = 0x00;				/*	No interrupt  */
    UART5->C2 |= (uint8_t)(UART_C2_TE_MASK | UART_C2_RE_MASK);	/*	Turn on  */
}

/**
 * @brief Initializes RFID module
 * 
 */
static void rfid_mod_init(void){
	/* 	Soft reset  */
	write_rfid_reg(0x01, 0x0F);

	delay_ms(50);

	/* 	Timer start after each send  */
	write_rfid_reg(0x2A, 0x8D);
	/* 	Lower bits of prescaler -> ~2hz ticks  */
	write_rfid_reg(0x2B, 0x3E);
	/* 	15ms timeout set  */
	write_rfid_reg(0x2C, 0x00);
	write_rfid_reg(0x2D, 0x1E);
	/* 	100% ASK  */
	write_rfid_reg(0x15, 0x40);
	/* 	Default value 0x6363 - ISO 14443A  */
	write_rfid_reg(0x11, 0x3D);

	/* 	Turn on antenna  */
	set_rfid_bits(0x14, 0x03);
}

/**
 * @brief Checks if card / chip was scanned
 * 
 * @return true if succesfull | 
 * @return false  otherwise
 */
static bool card_await(void){
	uint8_t reqa_byte = 0x26;
	uint8_t resp_list[2] = {0};

	uint8_t card_resp = rfid_card(&reqa_byte, 1, 7, resp_list, 2);

	if (card_resp == 2){
		uart_send_str("CARD / CHIP SCANNED...");
		uart_newline();
		return true;
	} else {
		return false;
	}
}

/*	Time left on beep  */
static volatile uint32_t beeps_left = 0;

/*	Normal beep tone  */
#define BEEP_DIV_NORMAL 1u
/*	Low beep tone  */
#define BEEP_DIV_LOW 3u
/*	Current beep tone  */
static volatile uint32_t beep_div = BEEP_DIV_NORMAL;
/*	Helper counter for low tone  */
static volatile uint32_t beep_div_cnt = 0;

/**
 * @brief Sets the tone of the beep and time left on it.
 * PIT interrupt handles beeping.
 * 
 * @param ms number of miliseconds
 */
static void beep(uint32_t ms){
	beep_div = BEEP_DIV_NORMAL;
	beeps_left = ms * 4;
}

/**
 * @brief Sets the low tone of beep and time left on it.
 * PIT interrupt handles beeping.
 * 
 * @param ms time to beep in miliseconds
 */
static void beep_low(uint32_t ms){
	beep_div = BEEP_DIV_LOW;
	beeps_left = ms * 4;
}

/**
 * @brief Waits until previous beep is finished.
 * 
 */
static void beep_wait(void){
	while (beeps_left > 0) { }
}

/**
 * @brief Performs fast double beep
 * 
 * @param ms Time for each beep in miliseconds
 */
static void beep_double(uint32_t ms){
	beep_wait();
	delay_ms(100);
	beep(ms);
	beep_wait();
	delay_ms(100);
	beep(ms);
	beep_wait();
}

/*	Miliseccond counter for LED blinking  */
static volatile uint32_t lock_clock_ms = 0;

/*	True if 10s counter is active - for LED and buzzer synchronization  */
static volatile bool countdown_active = false;


/**
 * @brief Returns lock_clock_ms
 * 
 */
static inline uint32_t lock_clock(void){
	return lock_clock_ms;
}

/**
 * @brief LED blinking interruption handle
 * 
 */
void PIT0_IRQHandler(void){
	/* 	Clear TFLG  */
	PIT->CHANNEL[0].TFLG = PIT_TFLG_TIF_MASK;
	lock_clock_ms++;

	/*	LOCKING mode - RED and GREEN blink at steady pace  */
	if (BLINK_MODE == B_LOCKING){
		/*	Synchronized beep and LED blink  */
		if (countdown_active && lock_clock_ms == 1) beep(250);

		if (lock_clock_ms <= 750) PTA->PSOR = RED | GREEN;
		else PTA->PCOR = LED_ALL;

		if (lock_clock_ms >= 1000) lock_clock_ms = 0;

	/*	UNLOCKING mode - Fast RED flashing  */
	} else if (BLINK_MODE == B_UNLOCKING){
		if (lock_clock_ms <= 200) PTA->PSOR = RED;
		else PTA->PCOR = LED_ALL;

		if (lock_clock_ms >= 400) lock_clock_ms = 0;

	/*	TRIGGERED mode - Rapid RED blinking and beeping  */
	} else if (BLINK_MODE == B_TRIGGERED){
		if (lock_clock_ms == 1) beep(100);

		if (lock_clock() <= 150) PTA->PSOR = RED;
		else PTA->PCOR = LED_ALL;

		if (lock_clock() >= 200) lock_clock_ms = 0;
	
	/*	LOCKED mode - Steady low interval RED blink*/
	} else if (BLINK_MODE == B_LOCKED){
		if (lock_clock() <= 200) PTA->PSOR = RED;
		else PTA->PCOR = LED_ALL;

		if (lock_clock() >= 4000) lock_clock_ms = 0;
	}
}

/*	Milisecond counter used for makeshift debounce for membrane keypad  */
static volatile uint32_t mem_key_clock_ms = 0;

/**
 * @brief Returns mem_key_clock_ms
 */
static inline uint32_t mem_key_clock(void){
	return mem_key_clock_ms;
}

/**
 * @brief Membrane keypad "debounce" clock interrupt handle. Increments counter
 * 
 */
void PIT1_IRQHandler(void){
	PIT->CHANNEL[1].TFLG = PIT_TFLG_TIF_MASK;
	mem_key_clock_ms++;
}

/*	Milisecond counter for countdown usage  */
static volatile uint32_t alarm_time_ms = 0;

/**
 * @brief Returns alarm_time_ms 
 */
static inline uint32_t alarm_clock(void){
	return alarm_time_ms;
}

/**
 * @brief Countdown counter interrupt handle. Increments counter
 * 
 */
void PIT2_IRQHandler(void){
	PIT->CHANNEL[2].TFLG = PIT_TFLG_TIF_MASK;
	alarm_time_ms++;
}

/**
 * @brief Buzzer clock interrupt handle
 * 
 */
void PIT3_IRQHandler(void){
	PIT->CHANNEL[3].TFLG = PIT_TFLG_TIF_MASK;

	/*	Checks if beep is finished  */
	if (beeps_left > 0){
		beeps_left--;
		/*	Toggle buzzer pin every beep_div ticks - sets tone (normal 2 kHz, low ~667 Hz)  */
		if (++beep_div_cnt >= beep_div){
			beep_div_cnt = 0;
			PTA->PTOR = (1u << 4);
		}
	} else {
		beep_div_cnt = 0;
		PTA->PCOR = (1u << 4);
	}
}

/*	Helper counter for last membrane keypad input  */
volatile uint32_t time_since_press = 0;

/**
 * @brief Disables interruption from membrane keypad
 * 
 */
static void block_interrupt_keypad(void){
	NVIC_DisableIRQ(PORTA_IRQn);
}

/**
 * @brief Enables interruptions ffrom membrane keypad
 * 
 */
static void unblock_interrupt_keypad(void){

	PORTA->ISFR = PORT_ISFR_ISF_MASK;
	NVIC_ClearPendingIRQ(PORTA_IRQn);

	for (uint8_t i = 0; i < sizeof(input); i++) input[i] = 0;
	input_idx = 0;

	NVIC_EnableIRQ(PORTA_IRQn);
}

/*	True if unlocking triggered by keypad and card is needed to unblock */
static volatile bool unlock_card_needed = false;

/**
 * @brief Membrane keypad interrupt handle
 * 
 */
void PORTA_IRQHandler(void)
{
	/*	Clears interrupt flag  */
	uint32_t flags = PORTA->ISFR;
	PORTA->ISFR = flags;
	if (!(flags & COL_MASK)) return;

	/*	Check for multiclick  */
	if (mem_key_clock() - time_since_press < 150) return;

	/*	In LOCKED state invoke UNLOCKING and block interrupts  */
	if (ALARM_STATE == LOCKED){
		ALARM_STATE = UNLOCKING;
		BLINK_MODE = B_UNLOCKING;

		block_interrupt_keypad();
		unlock_card_needed = true;

		lock_clock_ms = 0;
		uart_send_str("ALARM STATE - UNLOCKING...");
		uart_newline();
		NVIC_ClearPendingIRQ(PORTA_IRQn);
		return;
	}

	uint8_t out_key = 0;

	/*	Find the key that was pressed  */
	/*	Log 1 to all rows and clear one at a time  */
	for (int row = 0; row < 4 && !out_key; row++){
		PTA->PSOR = ROW_MASK;
		PTA->PCOR = (1u << row_pins[row]);
		delay_us(5);

		/*	Get state of all pins  */
	    uint32_t mem_key = PTA->PDIR;
		/*	Match state of log 0 row against all log 1 colums, if 0 key found  */
	    for (int col = 0; col < 4; col++){
	    	if (!(mem_key & (1u << col_pins[col]))){
	    		out_key = char_map[row][col];
	    		break;
	    	}
	    }
	}

	if (!out_key){
		PTA->PCOR = ROW_MASK;
		PORTA->ISFR = COL_MASK;
		NVIC_ClearPendingIRQ(PORTA_IRQn);
		return;
	}

	/*	Store last click time  */
	time_since_press = mem_key_clock();

	PTA->PCOR = ROW_MASK;
	delay_us(5);
	PORTA->ISFR = COL_MASK;

	/*	# key used for clearing input  */
	if (out_key == '#'){
		if (BLINK_MODE != B_TRIGGERED) beep(150);
		for (uint8_t i = 0; i < sizeof(input); i++) input[i] = 0;
		input_idx = 0;
		uart_newline();
		uart_send_str("** cleared **");
		uart_newline();
		NVIC_ClearPendingIRQ(PORTA_IRQn);
		return;
	}

	/*	Store input until given length  */
	if (input_idx < 4){
		input[input_idx++] = out_key;
		if (BLINK_MODE != B_TRIGGERED) beep(150);
	}
	uart_send_char(out_key);

	NVIC_ClearPendingIRQ(PORTA_IRQn);
}

/**
 * @brief PIR module interrupt handle
 * 
 */
void PORTE_IRQHandler(void){
	PORTE->ISFR = PORT_ISFR_ISF_MASK;

	/*	Only handle interruption in LOCKED state  */
	if (ALARM_STATE == LOCKED){
		uart_send_str("** MOTION DETECTED **");
		uart_newline();
		ALARM_STATE = UNLOCKING;
		BLINK_MODE = B_UNLOCKING;

		block_interrupt_keypad();
		unlock_card_needed = true;

		lock_clock_ms = 0;
		uart_send_str("ALARM STATE - UNLOCKING...");
		uart_newline();
	}

	NVIC_ClearPendingIRQ(PORTE_IRQn);
}

/**
 * @brief Initializes all PITx
 * 
 */
static void pit_init(void){
	/*	Starts PIT clock  */
	SIM->SCGC6 |= SIM_SCGC6_PIT_MASK;
	PIT->MCR = 0;

	uint32_t outdiv_2 = (SIM->CLKDIV1 & SIM_CLKDIV1_OUTDIV2_MASK) >> SIM_CLKDIV1_OUTDIV2_SHIFT;
    uint32_t bus  = SystemCoreClock / (outdiv_2 + 1);

	/* PIT0 = Clock for (un)locking time span */
    PIT->CHANNEL[0].LDVAL = (bus / 1000) - 1;
    PIT->CHANNEL[0].TFLG  = PIT_TFLG_TIF_MASK;
    PIT->CHANNEL[0].TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;
	
	/* PIT1 = Clock for membrane keypad - debounce (ish) */
	PIT->CHANNEL[1].LDVAL = (bus / 1000) - 1;
    PIT->CHANNEL[1].TFLG  = PIT_TFLG_TIF_MASK;
    PIT->CHANNEL[1].TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;

	/* PIT2 = Clock for till-trigger countdown */
	PIT->CHANNEL[2].LDVAL = (bus / 1000) - 1;
    PIT->CHANNEL[2].TFLG  = PIT_TFLG_TIF_MASK;
    PIT->CHANNEL[2].TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;

	/* PIT3 = Clock for buzzer */
	PIT->CHANNEL[3].LDVAL = (bus / 4000) - 1;
    PIT->CHANNEL[3].TFLG  = PIT_TFLG_TIF_MASK;
    PIT->CHANNEL[3].TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;

    NVIC_ClearPendingIRQ(PIT0_IRQn);
    NVIC_EnableIRQ(PIT0_IRQn);

	NVIC_ClearPendingIRQ(PIT1_IRQn);
    NVIC_EnableIRQ(PIT1_IRQn);

	NVIC_ClearPendingIRQ(PIT2_IRQn);
    NVIC_EnableIRQ(PIT2_IRQn);

	NVIC_ClearPendingIRQ(PIT3_IRQn);
    NVIC_EnableIRQ(PIT3_IRQn);
}

/**
 * @brief Compares inputed code against correct one
 * 
 * @return true if correct
 * @return false otherwise
 */
static bool compare_code(void){
	return (memcmp(code, (const void *)input, 4) == 0);
}

/**
 * @brief Main locking mechanism
 * 
 */
static void locking_mech(void){
	/*	Clear input  */
	for (uint8_t i = 0; i < sizeof(input); i++) input[i] = 0;
	input_idx = 0;

	/* 	Set alarm clock and switch alarm state  */
	alarm_time_ms = 0;
	ALARM_STATE = LOCKING;
	BLINK_MODE = B_LOCKING;
	lock_clock_ms = 0;
	uart_send_str("ALARM STATE - LOCKING...");
	uart_newline();

	/*	If no input given switch state to IDLE  */
	while (input_idx == 0) {
		if (card_await()) alarm_time_ms = 0;

		if (alarm_clock() >= 5000){

			block_interrupt_keypad();

			ALARM_STATE = IDLE;
			BLINK_MODE = B_IDLE;
			PTA->PCOR = LED_ALL;
			uart_send_str("No input till 5s - IDLE...");
			uart_newline();
			return;
		}
	}

	/*	10s countdown to input correct code, only one try  */
	alarm_time_ms = 0;
	while (input_idx < 4){ 
		if (alarm_clock() >= 10000) {

			block_interrupt_keypad();

			ALARM_STATE = IDLE;
			BLINK_MODE = B_IDLE;
			PTA->PCOR = LED_ALL;
			uart_newline();
			uart_send_str("No password till 10s...");
			uart_newline();
			uart_send_str("input: ");
			uart_send_str((const char *)input);
			uart_newline();
			return;
		}
	}
	/*	Code inputed correctly  */
	if (compare_code()) {
		uart_newline();
		uart_send_str("Correct password - LOCKING...");
		uart_newline();
		uart_send_str("input: ");
		uart_send_str((const char *)input);
		uart_newline();

		beep_double(100);

		/*	Synchronized start to countdown for LED and buzzer  */
		countdown_active = true;
		lock_clock_ms = 0;
		alarm_time_ms = 0;

		return;
	}

	/*	Incorrect code block keypad and state to IDLE  */
	
	block_interrupt_keypad();

	beep_wait();
	delay_ms(100);
	beep_low(200);

	BLINK_MODE = B_IDLE;
	PTA->PCOR = LED_ALL;
	PTA->PSOR = RED;
	ALARM_STATE = IDLE;
	uart_newline();
	uart_send_str("Incorrect or no password - IDLE...");
	uart_newline();
	uart_send_str("input: ");
	uart_send_str((const char *)input);
	uart_newline();
	delay_ms(500);
	PTA->PCOR = LED_ALL;
}

/**
 * @brief Main unlocking mechanism
 * 
 */
static void unlocking_mech(void){
	beep_double(100);

	/*	Set 10s countdown to scan card and input code  */
	alarm_time_ms = 0;

	/*	Unlocking state achieved through keypad interruption, card scan needed to unblock  */
	if (unlock_card_needed){
		unlock_card_needed = false;
		uart_send_str("Scan card to continue...");
		uart_newline();

		while (!card_await()){
			if (alarm_clock() >= 10000) {
				block_interrupt_keypad();

				ALARM_STATE = TRIGGERED;
				BLINK_MODE = B_TRIGGERED;
				lock_clock_ms = 0;
				PTA->PCOR = LED_ALL;
				uart_newline();
				uart_send_str("** ALARM TRIGGERED **");
				uart_newline();
				uart_send_str(" -- timeout -- ");
				uart_newline();
				return;
			}
		}

		unblock_interrupt_keypad();
	}

	/*	Clear input  */
	for (uint8_t i = 0; i < sizeof(input); i++) input[i] = 0;
	input_idx = 0;

	uint8_t wrong_attempts = 0;
	uint32_t elapsed_ms = 0;

	/*	3 attempts to input correct code in addition to 10s countdown  */
	while (wrong_attempts < 3){
		while (input_idx < 4){ 
			if (alarm_clock() >= 10000) {

				block_interrupt_keypad();

				ALARM_STATE = TRIGGERED;
				BLINK_MODE = B_TRIGGERED;
				lock_clock_ms = 0;
				PTA->PCOR = LED_ALL;
				uart_newline();
				uart_send_str("** ALARM TRIGGERED **");
				uart_newline();
				uart_send_str(" -- timeout -- ");
				uart_newline();
				return;
			}
		}
		/*	Code is correct  */
		if (compare_code()) {

			block_interrupt_keypad();

			beep_double(100);

			ALARM_STATE = IDLE;
			BLINK_MODE = B_IDLE;
			PTA->PCOR = LED_ALL;
			PTA->PSOR = GREEN;
			delay_ms(250);
			PTA->PCOR = LED_ALL;
			uart_newline();
			uart_send_str("Correct password - UNLOCKING...");
			uart_newline();
			uart_send_str("IDLE...");
			uart_newline();
			return;
		} else {
			/*	Stop of countdown for input reset, no stoping results in <10s time to unlock  */
			elapsed_ms = alarm_clock();

			beep_wait();
			delay_ms(100);
			beep_low(200);

			if (++wrong_attempts > 2) break;
		}

		/*	Incorrect code, increment wrong attempt counter  */
		uart_newline();
		uart_send_str("Incorrect! Attempts remaining: ");
		uart_send_num(3 - wrong_attempts);
		uart_newline();
		
		for (uint8_t i = 0; i < sizeof(input); i++) input[i] = 0;
		input_idx = 0;

		delay_ms(250);

		alarm_time_ms = elapsed_ms;
	}

	/*	Block keypad and trigger alarm  */
	block_interrupt_keypad();
	
	ALARM_STATE = TRIGGERED;
	BLINK_MODE = B_TRIGGERED;
	lock_clock_ms = 0;
	PTA->PCOR = LED_ALL;
	uart_newline();
	uart_send_str("** ALARM TRIGGERED **");
	uart_newline();
	uart_send_str(" -- 3x wrong password -- ");
	uart_newline();
}


/**
 * @brief Main application entry
 * 
 */
int main(void) {

    /* 	Init board hardware. */
	BOARD_InitBootPins();
    BOARD_InitBootClocks();
    BOARD_InitBootPeripherals();

	/*	Init system clock, pins, pit and uart5  */
    systick_init();
    pins_init();
	pit_init();
    uart5_init();

	delay_ms(50);
	
	rfid_mod_init();


	/* TEST -- RFID module INIT ------------------- */
	/* uint8_t rfid_status_0 = read_rfid_reg(0x14); */
	/* uart_send_str("TxControlReg: "); */
	/* uart_send_hex(rfid_status_0); */
	/* uart_newline(); */
	/* END TEST ----------------------------------- */

	/* TEST -- RFID module SPI setup -------------- */
	/* uint8_t rfid_status = read_rfid_reg(0x37); */
	/* uart_send_str("VER: "); */
	/* uart_send_hex(rfid_status); */
	/* uart_newline(); */

	/* write_rfid_reg(0x2D, 0x5A); */
	/* uint8_t test_rrfid = read_rfid_reg(0x2D); */
	/* uart_send_str("R_0x2D: "); */
	/* uart_send_hex(test_rrfid); */
	/* uart_newline(); */

	/* write_rfid_reg(0x2D, 0xA5); */
	/* uint8_t test_rrfid_2 = read_rfid_reg(0x2D); */
	/* uart_send_str("R_0x2D: "); */
	/* uart_send_hex(test_rrfid_2); */
	/* uart_newline(); */
	/* END TEST ----------------------------------- */


	/*	Helper variable for storing second change during locking countdown  */
	volatile static uint32_t last_sec_recorded = 0;
	/*	Helper variable for storing current second during locking countdown  */
	volatile static uint32_t current_sec = 0;
    
    while(1) {
		switch(ALARM_STATE){
			/*	No blinking and beeping, keypad and motion disabled  */
			case IDLE:
				/*	Check for card scanning  */
				if (card_await()){
					unblock_interrupt_keypad();
					last_sec_recorded = 0;
					locking_mech();
				}
				break;
			
			/*	Steady RED and GREEN blinking and beeping for 10s, then LOCKED  */
			case LOCKING:
				if (alarm_clock() >= 10000){
					countdown_active = false;
					ALARM_STATE = LOCKED;
					BLINK_MODE = B_LOCKED;
					lock_clock_ms = 0;
					PTA->PCOR = LED_ALL;
					uart_newline();
					uart_send_str("LOCKED & ARMED...");
					uart_newline();
					beep_double(100);
					break;
				}

				current_sec = 10 - (alarm_clock() / 1000);

				if (current_sec != last_sec_recorded){
					last_sec_recorded = current_sec;
					uart_send_char('\r');
					uart_send_str("LOCKED in: ");
					uart_send_num(current_sec);
				}
				break;

			/*	Steady RED blink with long pause  */
			case LOCKED:
				/*	Check for scanned card, normally motion or keypad interrupt  */
				if (card_await()){
					ALARM_STATE = UNLOCKING;
					BLINK_MODE = B_UNLOCKING;
					lock_clock_ms = 0;
					uart_send_str("ALARM STATE - UNLOCKING...");
					uart_newline();
					break;
				}
				break;
			
			/*	Fast blinking, start unlock mechanism  */
			case UNLOCKING:
				PTA->PCOR = LED_ALL;
				unlocking_mech();
				break;
			
			/*	rapid RED blinking and beeping  */
			case TRIGGERED:
				/*	Check if card scanned, unblock keypad  */
				if (card_await()){
					unblock_interrupt_keypad();

					ALARM_STATE = UNLOCKING;
					BLINK_MODE = B_TRIGGERED;
					lock_clock_ms = 0;
					uart_send_str("ALARM STATE - UNLOCKING...");
					uart_newline();
					break;
				}

				break;
				
			default:
				break;
		}
		delay_ms(50);
    }
    return 0 ;
}
