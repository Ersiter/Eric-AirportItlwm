/*
* Copyright (C) 2020  钟先耀
*
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation; either version 2 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*/

#ifndef FwData_h
#define FwData_h

#include <string.h>
#include <sys/_malloc.h>
#include <sys/errno.h>
#include <libkern/zlib.h>
#include <zutil.h>

struct FwDesc {
    const char *name;
    const unsigned char *var;
    unsigned size;
    unsigned rawSize;
};

#define IWL_FW(fw_name, fw_var, fw_size, raw_size) \
    .name = fw_name, .var = fw_var, .size = fw_size, .rawSize = raw_size

extern const struct FwDesc fwList[];
extern const int fwNumber;

static inline const FwDesc *getFWDescByName(const char *name)
{
    for (int i = 0; i < fwNumber; i++)
        if (strcmp(fwList[i].name, name) == 0)
            return &fwList[i];
    return nullptr;
}

template <typename T>
static int loadFirmwareImage(const char *name, T *&data, size_t &size)
{
    const auto *image = getFWDescByName(name);
    if (!image)
        return ENOENT;

    z_stream stream = {};
    stream.zalloc = zcalloc;
    stream.zfree = zcfree;
    int err = inflateInit(&stream);
    if (err != Z_OK)
        return err == Z_MEM_ERROR ? ENOMEM : EINVAL;

    auto *bytes = static_cast<unsigned char *>(::malloc(image->rawSize, 1, 1));
    if (!bytes) {
        inflateEnd(&stream);
        return ENOMEM;
    }
    stream.next_in = const_cast<unsigned char *>(image->var);
    stream.avail_in = image->size;
    stream.next_out = bytes;
    stream.avail_out = image->rawSize;
    err = inflate(&stream, Z_FINISH);
    const bool complete = err == Z_STREAM_END && !stream.avail_in &&
        stream.total_out == image->rawSize;
    if (inflateEnd(&stream) != Z_OK || !complete) {
        ::free(bytes);
        return err == Z_MEM_ERROR ? ENOMEM : EINVAL;
    }
    data = bytes;
    size = image->rawSize;
    return 0;
}

#endif /* FwData_h */
