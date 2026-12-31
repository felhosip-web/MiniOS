#include "kernel/kit.h"
#include "drivers/video.h"
#include "lib/kprintf.h"

static void cmd_grafika(const char *arg) {
    (void)arg;
    video_show_and_wait();
    kprintf("Visszateres a szoveges konzolra (VGA allapot visszaallitva).\n");
}
COMMAND("grafika|gfx", "", "Minimalis grafikus mod (ESC/q: kilepes)", cmd_grafika);
