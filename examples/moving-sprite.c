#include <stdio.h>
#include <stdlib.h>

#define SNAKELET_IMPLEMENTATION
#include "../snakelet.h"

struct sprite {
    double x;
    double y;
    unsigned int frames;
};

static snakelet_status draw_sprite(snakelet_vm *vm, void *context)
{
    struct sprite *sprite = (struct sprite *)context;
    void *handle;
    double x, y;
    if (snakelet_top(vm) != 3 ||
        snakelet_handle_at(vm, 0, &handle) != SNAKELET_OK ||
        handle != sprite ||
        snakelet_number_at(vm, 1, &x) != SNAKELET_OK ||
        snakelet_number_at(vm, 2, &y) != SNAKELET_OK)
        return SNAKELET_TYPE_ERROR;
    sprite->x = x;
    sprite->y = y;
    ++sprite->frames;
    printf("Frame %u: sprite at (%.0f, %.0f)\n", sprite->frames, x, y);
    return SNAKELET_OK;
}

static const char script[] =
    "def make_update():\n"
    "    local x = 24\n"
    "    def step(dt):\n"
    "        x = x + 60 * dt\n"
    "        draw_sprite(player_sprite, x, 16)\n"
    "    return step\n"
    "update = make_update()\n";

int main(void)
{
    struct sprite sprite = {0, 0, 0};
    snakelet_vm *vm = snakelet_open(NULL, NULL);
    snakelet_ref *update = NULL;
    snakelet_error error;
    unsigned int frame;
    int result = EXIT_FAILURE;

    if (!vm) {
        fputs("Could not open the Snakelet VM\n", stderr);
        return result;
    }
    if (snakelet_push_handle(vm, &sprite) != SNAKELET_OK ||
        snakelet_set_global(vm, "player_sprite", 0) != SNAKELET_OK ||
        snakelet_push_native(vm, draw_sprite, &sprite) != SNAKELET_OK ||
        snakelet_set_global(vm, "draw_sprite", 1) != SNAKELET_OK ||
        snakelet_pop(vm, 2) != SNAKELET_OK)
        goto finished;
    if (snakelet_eval_named(vm, "moving-sprite", script, sizeof(script) - 1, &error) != SNAKELET_OK) {
        fprintf(stderr, "%s:%lu: %s\n", error.source, (unsigned long)error.line, error.message);
        goto finished;
    }
    if (snakelet_get_global(vm, "update") != SNAKELET_OK ||
        snakelet_retain(vm, 0, &update) != SNAKELET_OK ||
        snakelet_pop(vm, 1) != SNAKELET_OK)
        goto finished;
    for (frame = 0; frame < 3; ++frame) {
        if (snakelet_push_ref(vm, update) != SNAKELET_OK ||
            snakelet_push_number(vm, 1.0 / 60.0) != SNAKELET_OK)
            goto finished;
        if (snakelet_call(vm, 1, &error) != SNAKELET_OK) {
            fprintf(stderr, "%s:%lu: %s\n", error.source, (unsigned long)error.line, error.message);
            goto finished;
        }
        if (snakelet_pop(vm, 1) != SNAKELET_OK)
            goto finished;
    }
    if (sprite.frames == 3 && sprite.x == 27 && sprite.y == 16)
        result = EXIT_SUCCESS;

finished:
    if (update)
        snakelet_release(vm, update);
    snakelet_close(vm);
    if (result != EXIT_SUCCESS)
        fputs("The sprite update did not complete\n", stderr);
    return result;
}
