#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>
#include "hello-client-protocol.h"

static struct hello *hello;

static void hello_greeting(void *data, struct hello *hello,
                           const char *message)
{
    (void)data;
    (void)hello;
    printf("server says: %s\n", message);
}

static const struct hello_listener hello_listener = {
    .greeting = hello_greeting,
};

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version)
{
    (void)data;
    if (strcmp(interface, hello_interface.name) == 0) {
        hello = wl_registry_bind(registry, name, &hello_interface,
                                 version < 1 ? version : 1);
        hello_add_listener(hello, &hello_listener, NULL);
    }
}

static void registry_global_remove(void *data, struct wl_registry *registry,
                                   uint32_t name)
{
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

int main(void)
{
    struct wl_display *display = wl_display_connect(NULL);
    if (display == NULL) {
        fprintf(stderr, "wl_display_connect failed\n");
        return EXIT_FAILURE;
    }

    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    wl_display_roundtrip(display);

    if (hello == NULL) {
        fprintf(stderr, "hello global not found\n");
        return EXIT_FAILURE;
    }

    hello_greet(hello, "wayland");
    wl_display_roundtrip(display);

    hello_destroy(hello);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return EXIT_SUCCESS;
}
