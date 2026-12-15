/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Bardia Moshiri <bardia@furilabs.com>
 */

#ifndef ORGANICMAPS_DISPLAY_H
#define ORGANICMAPS_DISPLAY_H

#include "drape/graphics_context_factory.hpp"

struct DisplaySurface : dp::GraphicsContextFactory {
    virtual bool read(void *pixels, size_t bytes, size_t stride, uint64_t &serial) = 0;
};

std::unique_ptr<DisplaySurface>
create_display(unsigned width, unsigned height, std::function<void(uint64_t)> ready);

#endif
