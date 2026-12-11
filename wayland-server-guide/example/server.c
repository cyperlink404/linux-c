#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server.h>
#include "hello-server-protocol.h"

static void hello_greet(struct wl_client *client, struct wl_resource *resource,
                        const char *name)
{
    (void)client;
    char message[256];
    snprintf(message, sizeof message, "hello, %s!", name);
    hello_send_greeting(resource, message);
}

static const struct hello_interface hello_implementation = {
    .greet = hello_greet,
};

static void bind_hello(struct wl_client *client, void *data,
                       uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *resource =
        wl_resource_create(client, &hello_interface, (int)version, id);
    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &hello_implementation,
                                   NULL, NULL);
}

int main(void)
{
    struct wl_display *display = wl_display_create();
    if (display == NULL) {
        fprintf(stderr, "wl_display_create failed\n");
        return EXIT_FAILURE;
    }

    const char *socket = wl_display_add_socket_auto(display);
    if (socket == NULL) {
        fprintf(stderr, "wl_display_add_socket_auto failed\n");
        wl_display_destroy(display);
        return EXIT_FAILURE;
    }

    if (wl_global_create(display, &hello_interface, 1, NULL, bind_hello) == NULL) {
        fprintf(stderr, "wl_global_create failed\n");
        wl_display_destroy(display);
        return EXIT_FAILURE;
    }

    fprintf(stderr, "hello server on %s\n", socket);
    wl_display_run(display);
    wl_display_destroy(display);
    return EXIT_SUCCESS;
}
