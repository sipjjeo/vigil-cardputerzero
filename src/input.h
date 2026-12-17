#ifndef VIGIL_INPUT_H
#define VIGIL_INPUT_H

typedef enum {
    VK_NONE = 0,
    VK_CHAR,        /* ch set (printable ASCII) */
    VK_UP,
    VK_DOWN,
    VK_LEFT,
    VK_RIGHT,
    VK_ENTER,
    VK_ESC,         /* short press */
    VK_ESC_LONG,
    VK_BACKSPACE,
    VK_TAB,
    VK_HOME
} vk_type_t;

typedef struct {
    vk_type_t type;
    char ch;
} vkey_t;

/* Open the TCA8418 evdev (or path forced by --input / VIGIL_INPUT). Returns 0 ok, -1 none. */
int input_init(const char *forced_path);
void input_shutdown(void);
/* Non-blocking: returns 1 and fills out when a key is available. */
int input_poll(vkey_t *out);
void input_inject(vkey_t k); /* for host simulation / self-test */
/* CardputerZero F/X/Z/C -> arrow aliases are disabled while typing text. */
void input_set_text_mode(int text_mode);

#endif