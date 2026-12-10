/*
 * Dual-channel EMS - ATmega32 @ 16 MHz  (menu version)
 * Logic-level bench test pulses on PD4 (CH1) and PD5 (CH2), independent.
 * Bench/oscilloscope only. Do not connect to a person or a high-voltage output stage.
 *
 * Pins
 *   Keypad 3x4 : rows R1..R4 = PB0..PB3 (pins 1..4)  -> outputs
 *                columns C1..C3 = PD0..PD2 (pins 14..16) -> inputs with pull-up
 *   LCD I2C    : SCL = PC0 (pin 22), SDA = PC1 (pin 23), PCF8574 address 0x27
 *   Outputs    : CH1 pulse = PD4 (pin 18), CH2 pulse = PD5 (pin 19)
 *
 * LCD menu
 *   1) Select channel      : 1 = CH1, 2 = CH2
 *   2) Change what?        : 1 = Frequency, 2 = Width, * = back
 *   3) Edit frequency/width: type the number, # = confirm, * = clear (press again to go back)
 *
 * Frequency 1..100 Hz, pulse width 100..1000 us (rounded to the nearest 100 us).
 */

#define F_CPU 16000000UL

#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay.h>
#include <stdio.h>
#include <stdint.h>

/* LCD - PCF8574 */
#define PCF_ADDR 0x27    /* try 0x3F if the LCD stays blank */
#define I2C_TWBR 12      /* 400 kHz; use 72 (100 kHz) on the breadboard if the LCD glitches */

#define LCD_RS 0x01
#define LCD_EN 0x04
#define LCD_BL 0x08

/* Pulse outputs */
#define CH1_OUT PD4
#define CH2_OUT PD5

/* Keypad */
#define KP_ROW_MASK  0x0F                 /* PB0..PB3 */
#define KP_COL_SHIFT 0                    /* columns on PD0..PD2 */
#define KP_COL_MASK  (0x07 << KP_COL_SHIFT)

/* ---------------- Per-channel settings (index 0 = CH1, 1 = CH2) ---------------- */

static uint16_t freq_hz[2]   = {50, 30};
static uint16_t width_us[2]  = {200, 200};

/* Timer1 pulse generation (1 tick = 100 us) */
volatile uint16_t ch1_counter = 0;
volatile uint16_t ch2_counter = 0;
volatile uint16_t ch1_period_ticks = 200;
volatile uint16_t ch2_period_ticks = 333;
volatile uint16_t ch1_pw_ticks = 2;
volatile uint16_t ch2_pw_ticks = 2;

/* ---------------- Timer1 ---------------- */

void Timer1_Init(void)
{
    DDRD  |= (1 << CH1_OUT) | (1 << CH2_OUT);
    PORTD &= ~((1 << CH1_OUT) | (1 << CH2_OUT));

    /* CTC mode, prescaler 8: 0.5 us per count, OCR1A = 199 -> 100 us tick */
    TCCR1A = 0;
    TCCR1B = (1 << WGM12) | (1 << CS11);
    OCR1A = 199;

    TIMSK |= (1 << OCIE1A);
    sei();
}

void Update_Pulse_Timing(void)
{
    uint16_t p1 = (uint16_t)(10000UL / freq_hz[0]);
    uint16_t p2 = (uint16_t)(10000UL / freq_hz[1]);
    uint16_t w1 = width_us[0] / 100;
    uint16_t w2 = width_us[1] / 100;

    if (w1 < 1) w1 = 1;
    if (w2 < 1) w2 = 1;
    if (w1 >= p1) w1 = p1 - 1;
    if (w2 >= p2) w2 = p2 - 1;

    cli();
    ch1_period_ticks = p1;
    ch2_period_ticks = p2;
    ch1_pw_ticks = w1;
    ch2_pw_ticks = w2;
    sei();
}

ISR(TIMER1_COMPA_vect)
{
    /* Channel 1 */
    ch1_counter++;
    if (ch1_counter >= ch1_period_ticks)
        ch1_counter = 0;

    if (ch1_counter < ch1_pw_ticks)
        PORTD |= (1 << CH1_OUT);
    else
        PORTD &= ~(1 << CH1_OUT);

    /* Channel 2 */
    ch2_counter++;
    if (ch2_counter >= ch2_period_ticks)
        ch2_counter = 0;

    if (ch2_counter < ch2_pw_ticks)
        PORTD |= (1 << CH2_OUT);
    else
        PORTD &= ~(1 << CH2_OUT);
}

/* ---------------- I2C / TWI ---------------- */

void I2C_Init(void)
{
    TWSR = 0x00;
    TWBR = I2C_TWBR;
    TWCR = (1 << TWEN);
}

void I2C_Start(void)
{
    TWCR = (1 << TWINT) | (1 << TWSTA) | (1 << TWEN);
    while (!(TWCR & (1 << TWINT)));
}

void I2C_Stop(void)
{
    TWCR = (1 << TWINT) | (1 << TWSTO) | (1 << TWEN);
}

void I2C_Write(uint8_t data)
{
    TWDR = data;
    TWCR = (1 << TWINT) | (1 << TWEN);
    while (!(TWCR & (1 << TWINT)));
}

void PCF_Write(uint8_t data)
{
    I2C_Start();
    I2C_Write(PCF_ADDR << 1);
    I2C_Write(data);
    I2C_Stop();
}

/* ---------------- LCD ---------------- */

void LCD_Send(uint8_t data, uint8_t mode)
{
    uint8_t high = (data & 0xF0) | mode | LCD_BL;
    uint8_t low  = ((data << 4) & 0xF0) | mode | LCD_BL;

    PCF_Write(high | LCD_EN);
    _delay_us(1);
    PCF_Write(high & ~LCD_EN);

    PCF_Write(low | LCD_EN);
    _delay_us(1);
    PCF_Write(low & ~LCD_EN);
}

void LCD_Command(uint8_t cmd)
{
    LCD_Send(cmd, 0);
    if (cmd == 0x01 || cmd == 0x02)
        _delay_ms(2);
    else
        _delay_us(50);
}

void LCD_Char(char data)
{
    LCD_Send((uint8_t)data, LCD_RS);
}

void LCD_String(const char *str)
{
    while (*str)
    {
        LCD_Char(*str++);
    }
}

void LCD_SetCursor(uint8_t row, uint8_t col)
{
    uint8_t address = (row == 0) ? (0x80 + col) : (0xC0 + col);
    LCD_Command(address);
}

void LCD_Init(void)
{
    _delay_ms(50);

    PCF_Write(0x00);

    LCD_Command(0x33);
    LCD_Command(0x32);
    LCD_Command(0x28);
    LCD_Command(0x0C);
    LCD_Command(0x06);
    LCD_Command(0x01);

    _delay_ms(5);
}

/* writes one full 16-character line (pads with spaces) */
void LCD_Line(uint8_t row, const char *text)
{
    char line[17];
    snprintf(line, sizeof line, "%-16s", text);
    LCD_SetCursor(row, 0);
    LCD_String(line);
}

/* ---------------- Keypad 3x4 ---------------- */

static const char keymap[4][3] = {
    {'1', '2', '3'},
    {'4', '5', '6'},
    {'7', '8', '9'},
    {'*', '0', '#'}
};

void Keypad_Init(void)
{
    DDRB  |= KP_ROW_MASK;                       /* rows = outputs, idle high */
    PORTB |= KP_ROW_MASK;
    DDRD  &= (uint8_t)~KP_COL_MASK;             /* columns = inputs with pull-up */
    PORTD |= KP_COL_MASK;
}

/* returns the key currently pressed, or 0 */
char Keypad_Scan(void)
{
    for (uint8_t r = 0; r < 4; r++)
    {
        PORTB = (PORTB & (uint8_t)~KP_ROW_MASK) | (KP_ROW_MASK & (uint8_t)~(1 << r));
        _delay_us(5);

        uint8_t cols = (PIND & KP_COL_MASK) >> KP_COL_SHIFT;
        if (cols != 0x07)
        {
            for (uint8_t c = 0; c < 3; c++)
            {
                if (!(cols & (1 << c)))
                {
                    PORTB |= KP_ROW_MASK;
                    return keymap[r][c];
                }
            }
        }
    }

    PORTB |= KP_ROW_MASK;
    return 0;
}

/* returns a key only once per press */
char Keypad_Event(void)
{
    static char last = 0;
    char k = Keypad_Scan();
    char ev = (k && k != last) ? k : 0;
    last = k;
    return ev;
}

/* ---------------- Menu ---------------- */

typedef enum {
    ST_CHANNEL,      /* choose channel 1 or 2 */
    ST_MENU,         /* choose frequency / width */
    ST_EDIT_F,       /* type a new frequency */
    ST_EDIT_W        /* type a new width */
} State;

static State   state = ST_CHANNEL;
static uint8_t cur_ch = 0;            /* 0 = CH1, 1 = CH2 */
static char    buf[6] = "";
static uint8_t len = 0;

void Draw(void)
{
    char t[17];
    char typed[7];
    uint8_t i;

    switch (state)
    {
    case ST_CHANNEL:
        LCD_Line(0, "Select channel:");
        LCD_Line(1, "1:CH1    2:CH2");
        break;

    case ST_MENU:
        snprintf(t, sizeof t, "CH%u change what?", (unsigned)(cur_ch + 1));
        LCD_Line(0, t);
        LCD_Line(1, "1:Freq 2:Width");
        break;

    case ST_EDIT_F:
    case ST_EDIT_W:
    {
        uint8_t is_w = (state == ST_EDIT_W);
        uint16_t now = is_w ? width_us[cur_ch] : freq_hz[cur_ch];

        if (is_w)
            snprintf(t, sizeof t, "CH%u W 100-1000us", (unsigned)(cur_ch + 1));
        else
            snprintf(t, sizeof t, "CH%u F 1-100Hz", (unsigned)(cur_ch + 1));
        LCD_Line(0, t);

        i = 0;
        while (buf[i] && i < 5) { typed[i] = buf[i]; i++; }
        typed[i++] = '_';
        typed[i] = 0;

        snprintf(t, sizeof t, "%4u -> %-5s#OK", (unsigned)now, typed);
        LCD_Line(1, t);
        break;
    }

    }
}

static void Show_Invalid(uint8_t is_w)
{
    LCD_Line(0, "Invalid value");
    LCD_Line(1, is_w ? "Use 100-1000" : "Use 1-100");
    _delay_ms(1200);
}

/* applies the typed value to the selected channel; returns 1 if valid */
static uint8_t Apply_Value(uint8_t is_w, uint16_t v)
{
    if (!is_w)
    {
        if (v < 1 || v > 100)
            return 0;
        freq_hz[cur_ch] = v;
    }
    else
    {
        if (v < 100 || v > 1000)
            return 0;
        v = ((v + 50) / 100) * 100;              /* nearest 100 us */
        width_us[cur_ch] = v;
    }

    Update_Pulse_Timing();
    return 1;
}

/* ---------------- Main ---------------- */

int main(void)
{
    I2C_Init();
    LCD_Init();
    Keypad_Init();
    Update_Pulse_Timing();
    Timer1_Init();

    uint8_t redraw = 1;

    while (1)
    {
        char key = Keypad_Event();

        switch (state)
        {
        case ST_CHANNEL:
            if (key == '1')      { cur_ch = 0; state = ST_MENU; redraw = 1; }
            else if (key == '2') { cur_ch = 1; state = ST_MENU; redraw = 1; }
            break;

        case ST_MENU:
            if (key == '1')
            {
                state = ST_EDIT_F; len = 0; buf[0] = 0; redraw = 1;
            }
            else if (key == '2')
            {
                state = ST_EDIT_W; len = 0; buf[0] = 0; redraw = 1;
            }
            else if (key == '*')
            {
                state = ST_CHANNEL; redraw = 1;
            }
            break;

        case ST_EDIT_F:
        case ST_EDIT_W:
        {
            uint8_t is_w = (state == ST_EDIT_W);

            if (key >= '0' && key <= '9')
            {
                if (len < 4)
                {
                    buf[len++] = key;
                    buf[len] = 0;
                    redraw = 1;
                }
            }
            else if (key == '*')
            {
                if (len > 0)
                {
                    len = 0;
                    buf[0] = 0;
                }
                else
                {
                    state = ST_MENU;
                }
                redraw = 1;
            }
            else if (key == '#')
            {
                uint16_t v = 0;
                for (uint8_t i = 0; i < len; i++)
                    v = v * 10 + (uint16_t)(buf[i] - '0');

                if (len > 0 && Apply_Value(is_w, v))
                {
                    state = ST_MENU;
                }
                else
                {
                    Show_Invalid(is_w);
                }
                len = 0;
                buf[0] = 0;
                redraw = 1;
            }
            break;
        }
        }

        if (redraw)
        {
            Draw();
            redraw = 0;
        }

        _delay_ms(15);
    }
}