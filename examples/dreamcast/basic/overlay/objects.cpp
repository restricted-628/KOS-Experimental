/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
extern "C" {
    extern volatile unsigned overlay_events;
    volatile unsigned member_value;

    unsigned read_value(void) {
        return member_value;
    }
}

static struct Lifetime {
    Lifetime() {
        member_value = 42;
        ++overlay_events;
    }
    ~Lifetime() {
        ++overlay_events;
    }
} lifetime;
