/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Bardia Moshiri <bardia@furilabs.com>
 */

#ifndef ORGANICMAPS_RUNTIME_H
#define ORGANICMAPS_RUNTIME_H

#include "organicmaps.h"
#include "base/task_loop.hpp"

#include <glib.h>
#include <QThread>

/*
 * Organic Maps relies on Qt for its internal event loop and threading.
 * Since our library is meant for GLib based applications, we run the
 * engine on its own Qt thread and forward events to the application's
 * GLib main loop.
 */

/* Execute synchronous API operations on the dedicated engine thread. */
class EngineThread {
    QThread thread;
    QObject receiver;
    QThread *owner = QThread::currentThread();

public:
    EngineThread()
    {
        receiver.moveToThread(&thread);
        thread.start();
    }

    ~EngineThread()
    {
        QMetaObject::invokeMethod(&receiver, [this] { receiver.moveToThread(owner); },
                                  Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }

    template<class F>
    void run(F operation)
    {
        std::exception_ptr failure;

        /* Block the caller until the engine finishes the operation. */
        bool queued = QMetaObject::invokeMethod(&receiver, [&] {
            try {
                operation();
            } catch (...) {
                failure = std::current_exception();
            }
        }, Qt::BlockingQueuedConnection);

        if (!queued)
            throw std::runtime_error("Could not dispatch engine operation");

        if (failure)
            std::rethrow_exception(failure);
    }
};

/* Dispatch Organic Maps internal asynchronous tasks through the Qt event loop. */
class EngineTasks final : public QObject, public base::TaskLoop {
    std::function<void()> after;

public:
    explicit EngineTasks(std::function<void()> after) : after(std::move(after)) {}

    PushResult Push(Task &&task) override
    {
        auto run = [this, task = std::move(task)] {
            task();
            after();
        };

        return {QMetaObject::invokeMethod(this, std::move(run), Qt::QueuedConnection), kNoId};
    }

    PushResult Push(const Task &task) override
    {
        return Push(Task(task));
    }
};

/* Combine pending engine events and dispatch them through the application's GLib main context. */
class EventQueue {
    OrganicMapsEngine *engine;
    GMainContext *context = g_main_context_ref_thread_default();
    GSource *source = nullptr;
    std::mutex lock;
    unsigned pending = 0;
    uint64_t latest = 0;
    OrganicMapsCallback callback = nullptr;
    void *data = nullptr;

    static gboolean dispatch(gpointer user)
    {
        auto *queue = static_cast<EventQueue *>(user);
        std::unique_lock guard(queue->lock);

        /* Take ownership of the pending events and clear the scheduled source. */
        g_source_unref(std::exchange(queue->source, nullptr));
        auto events = std::exchange(queue->pending, 0u);
        auto listener = queue->callback;
        auto engine = queue->engine;
        auto data = queue->data;

        /* Release the lock before invoking application code. */
        guard.unlock();

        if (listener && events)
            listener(engine, events, data);

        return G_SOURCE_REMOVE;
    }

    void schedule()
    {
        /* Keep one pending dispatch source at most. */
        if (!pending || !callback || source)
            return;

        source = g_idle_source_new();
        g_source_set_priority(source, G_PRIORITY_DEFAULT);
        g_source_set_callback(source, dispatch, this, nullptr);
        g_source_attach(source, context);
    }

public:
    explicit EventQueue(OrganicMapsEngine *engine) : engine(engine) {}

    ~EventQueue()
    {
        listen(nullptr, nullptr);
        g_main_context_unref(context);
    }

    void listen(OrganicMapsCallback listener, void *user)
    {
        std::lock_guard guard(lock);

        if (callback || !listener)
            pending = 0;

        if (source) {
            g_source_destroy(source);
            g_source_unref(source);
            source = nullptr;
        }

        callback = listener;
        data = user;
        schedule();
    }

    void consumed(uint64_t serial)
    {
        std::lock_guard guard(lock);

        /* Suppress the frame notification only if the latest frame was consumed. */
        if (serial == latest)
            pending &= ~OM_EVENT_FRAME;
    }

    void notify(unsigned events, uint64_t serial = 0)
    {
        std::lock_guard guard(lock);
        if (events & OM_EVENT_FRAME)
            latest = serial;

        /* Combine pending notifications into a single callback. */
        pending |= events;
        schedule();
    }
};

#endif
