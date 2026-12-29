#include "app.h"
#include "platform.h"

int main(void)
{
    static App app;

    if (!app_init(&app)) {
        return 1;
    }

    platform_run_loop(app_frame, app_should_exit, &app);

    if (!platform_is_web()) {
        app_shutdown(&app);
    }

    return 0;
}
