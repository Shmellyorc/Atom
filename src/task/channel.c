#include "worker.h"

typedef struct
{
    uv_mutex_t mutex;
    uv_cond_t readable, writable;
    size_t capacity, count, head, tail;
    bool closed;
    AtomValue queue[];
} Channel;

static void finalize_channel(void *object, void *context)
{
    (void)context;
    Channel *channel = object;
    uv_cond_destroy(&channel->readable);
    uv_cond_destroy(&channel->writable);
    uv_mutex_destroy(&channel->mutex);
}

AtomStatus channel_create(AtomVM *vm, size_t capacity, AtomValue *out)
{
    if (!capacity || capacity > (SIZE_MAX - sizeof(Channel)) / sizeof(AtomValue))
    {
        return atom_error(vm, "channel capacity is out of range");
    }
    Channel *channel = mem_alloc(sizeof(*channel) + capacity * sizeof(*channel->queue));
    if (!channel)
    {
        return ATOM_NO_MEMORY;
    }
    channel->capacity = capacity;
    int result = uv_mutex_init(&channel->mutex);
    if (result < 0)
    {
        return atom_error(vm, uv_strerror(result));
    }
    result = uv_cond_init(&channel->readable);
    if (result < 0)
    {
        uv_mutex_destroy(&channel->mutex);
        return atom_error(vm, uv_strerror(result));
    }
    result = uv_cond_init(&channel->writable);
    if (result < 0)
    {
        uv_cond_destroy(&channel->readable);
        uv_mutex_destroy(&channel->mutex);
        return atom_error(vm, uv_strerror(result));
    }
    mem_finalize(channel, finalize_channel);
    *out = value_object(ATOM_CHANNEL, channel);
    return ATOM_OK;
}

AtomStatus channel_send(AtomVM *vm, AtomValue value, AtomValue item, uint64_t duration)
{
    if (value.type != ATOM_CHANNEL)
    {
        return atom_error(vm, "expected a channel");
    }
    Channel *channel = (Channel *)value.as.object;
    Transfer transfer;
    AtomValue message;
    AtomStatus status = transfer_begin(vm, NULL, &transfer);
    if (status == ATOM_OK)
    {
        status = transfer_value(vm, &transfer, item, &message);
    }
    if (status != ATOM_OK)
    {
        return status;
    }
    uint64_t start = uv_hrtime();
    uv_mutex_lock(&channel->mutex);
    while (channel->count == channel->capacity && !channel->closed && status == ATOM_OK)
    {
        status = task_pause(vm, &channel->mutex, &channel->writable, start, duration);
    }
    bool closed = channel->closed;
    if (status == ATOM_OK && !closed)
    {
        channel->queue[channel->tail] = message;
        channel->tail = (channel->tail + 1) % channel->capacity;
        ++channel->count;
        uv_cond_signal(&channel->readable);
    }
    uv_mutex_unlock(&channel->mutex);
    return status == ATOM_OK && closed ? atom_error(vm, "cannot send to a closed channel") : status;
}

AtomStatus channel_receive(AtomVM *vm, AtomValue value, uint64_t duration, AtomValue *out, bool *open)
{
    if (value.type != ATOM_CHANNEL)
    {
        return atom_error(vm, "expected a channel");
    }
    Channel *channel = (Channel *)value.as.object;
    uint64_t start = uv_hrtime();
    AtomStatus status = ATOM_OK;
    uv_mutex_lock(&channel->mutex);
    while (!channel->count && !channel->closed && status == ATOM_OK)
    {
        status = task_pause(vm, &channel->mutex, &channel->readable, start, duration);
    }
    if (status == ATOM_OK)
    {
        *open = channel->count != 0;
        *out = atom_null();
        if (*open)
        {
            *out = channel->queue[channel->head];
            channel->queue[channel->head] = atom_null();
            channel->head = (channel->head + 1) % channel->capacity;
            --channel->count;
            uv_cond_signal(&channel->writable);
        }
    }
    uv_mutex_unlock(&channel->mutex);
    return status;
}

AtomStatus channel_close(AtomVM *vm, AtomValue value, AtomValue *out)
{
    if (value.type != ATOM_CHANNEL)
    {
        return atom_error(vm, "expected a channel");
    }
    Channel *channel = (Channel *)value.as.object;
    uv_mutex_lock(&channel->mutex);
    *out = atom_bool(!channel->closed);
    channel->closed = true;
    uv_cond_broadcast(&channel->writable);
    uv_cond_broadcast(&channel->readable);
    uv_mutex_unlock(&channel->mutex);
    return ATOM_OK;
}
