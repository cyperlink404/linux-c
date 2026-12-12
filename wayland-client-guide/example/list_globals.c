#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version)
{
    (void)data;
    (void)registry;
    printf("global name=%u interface=%s version=%u\n",
           name, interface, version);
}

static void registry_global_remove(void *data, struct wl_registry *registry,
                                   uint32_t name)
{
    (void)data;
    (void)registry;
    printf("global removed: name=%u\n", name);
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

int main(void)
{
    struct wl_display *display = wl_display_connect(NULL);
    if (display == NULL) {
        fprintf(stderr, "cannot connect to Wayland display\n");
        return EXIT_FAILURE;
    }

    struct wl_registry *registry = wl_display_get_registry(display);
    if (registry == NULL) {
        fprintf(stderr, "wl_display_get_registry failed\n");
        wl_display_disconnect(display);
        return EXIT_FAILURE;
    }

    wl_registry_add_listener(registry, &registry_listener, NULL);

    if (wl_display_roundtrip(display) == -1) {
        fprintf(stderr, "roundtrip failed: %d\n", wl_display_get_error(display));
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return EXIT_FAILURE;
    }

    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return EXIT_SUCCESS;
}
