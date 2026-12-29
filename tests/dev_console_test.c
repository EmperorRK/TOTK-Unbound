// Standalone unit test for runtime/dev_console.c (compiled with -DDEV_CONSOLE_STANDALONE).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "dev_console.h"

int main(void) {
    // Gated off by default
    assert(!dev_console_enabled());
    assert(!dev_console_is_open());
    dev_console_toggle();
    assert(!dev_console_is_open());

    // Enabled by -dev
    dev_console_enable_cli();
    assert(dev_console_enabled());
    dev_console_toggle();
    assert(dev_console_is_open());
    dev_console_toggle();
    assert(!dev_console_is_open());

    // Built-in commands
    assert(dev_console_exec("help") == 1);
    assert(dev_console_exec("help tp") == 1);
    assert(dev_console_exec("pos") == 1);
    assert(dev_console_exec("tp lookout") == 1);
    assert(dev_console_exec("tp 100 -200 50") == 1);
    assert(dev_console_exec("tp back") == 1);
    assert(dev_console_exec("tp nonexistent") == 0);
    assert(dev_console_exec("give rupee 500") == 1);
    assert(dev_console_exec("give rupee -5") == 0);
    assert(dev_console_exec("time noon") == 1);
    assert(dev_console_exec("time 23:45") == 1);
    assert(dev_console_exec("time bad") == 0);
    assert(dev_console_exec("time reset") == 1);
    assert(dev_console_exec("bloodmoon status") == 1);
    assert(dev_console_exec("bloodmoon now") == 1);
    assert(dev_console_exec("collectibles") == 1);
    assert(dev_console_exec("get fps_limit") == 1);
    assert(dev_console_exec("set fps_limit 120") == 1);
    assert(dev_console_exec("bench status") == 1);
    assert(dev_console_exec("unknown_cmd") == 0);

    // Tab completion
    char comp[64];
    assert(dev_console_complete("bl", comp, sizeof comp) == 1);
    assert(strcmp(comp, "bloodmoon") == 0);
    assert(dev_console_complete("col", comp, sizeof comp) == 1);
    assert(strcmp(comp, "collectibles") == 0);
    assert(dev_console_complete("zzz", comp, sizeof comp) == 0);

    // History and clear
    assert(dev_console_history_count() > 5);
    assert(dev_console_line_count() > 5);
    dev_console_clear();
    assert(dev_console_line_count() == 0);

    printf("dev_console_test: all assertions passed\n");
    return 0;
}
