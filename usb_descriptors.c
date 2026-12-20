/* Two CDC interfaces: CDC0 is the Apple-1 terminal, CDC1 is the emulated ACIA. */
#include <string.h>
#include "tusb.h"
#include "pico/unique_id.h"
#include "device_config.h"

enum { STR_LANG = 0, STR_MANUFACTURER, STR_PRODUCT, STR_SERIAL, STR_TERMINAL, STR_ACIA };
enum { ITF_CDC0 = 0, ITF_CDC0_DATA, ITF_CDC1, ITF_CDC1_DATA, ITF_COUNT };

#define USB_VID 0x2E8A
#define USB_PID 0x10A1
#define SINGLE_DESC_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)
#define DUAL_DESC_LEN (TUD_CONFIG_DESC_LEN + 2 * TUD_CDC_DESC_LEN)

static const tusb_desc_device_t device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STR_MANUFACTURER,
    .iProduct = STR_PRODUCT,
    .iSerialNumber = STR_SERIAL,
    .bNumConfigurations = 1,
};

static const uint8_t single_desc[SINGLE_DESC_LEN] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_CDC1, 0, SINGLE_DESC_LEN, 0x80, 250),
    TUD_CDC_DESCRIPTOR(ITF_CDC0, STR_TERMINAL, 0x81, 8, 0x02, 0x82, 64),
};
static const uint8_t dual_desc[DUAL_DESC_LEN] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, DUAL_DESC_LEN, 0x80, 250),
    TUD_CDC_DESCRIPTOR(ITF_CDC0, STR_TERMINAL, 0x81, 8, 0x02, 0x82, 64),
    TUD_CDC_DESCRIPTOR(ITF_CDC1, STR_ACIA,     0x83, 8, 0x04, 0x84, 64),
};

static const char *const strings[] = {
    [STR_MANUFACTURER] = "Apple-1 on Pico",
    [STR_PRODUCT] = "Apple-1 Terminal",
    [STR_TERMINAL] = "Apple-1 Terminal",
    [STR_ACIA] = "68B50 ACIA",
};
static uint16_t string_desc[32];
static char serial_string[PICO_UNIQUE_BOARD_ID_SIZE_BYTES * 2 + 1];

uint8_t const *tud_descriptor_device_cb(void)
{
    return (const uint8_t *)&device_desc;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    return device_config.acia ? dual_desc : single_desc;
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    size_t len;
    if (index == STR_LANG) {
        string_desc[1] = 0x0409;
        len = 1;
    } else if (index == STR_SERIAL) {
        if (!serial_string[0])
            pico_get_unique_board_id_string(serial_string, sizeof serial_string);
        len = strlen(serial_string);
        for (size_t i = 0; i < len; ++i) string_desc[i + 1] = (uint8_t)serial_string[i];
    } else {
        if (index >= sizeof(strings) / sizeof(strings[0]) || !strings[index]) return NULL;
        const char *str = index == STR_PRODUCT && device_config.acia ? "Apple-1 Dual Serial" : strings[index];
        len = strlen(str);
        if (len > 31) len = 31;
        for (size_t i = 0; i < len; ++i) string_desc[i + 1] = (uint8_t)str[i];
    }
    string_desc[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * len + 2));
    return string_desc;
}
