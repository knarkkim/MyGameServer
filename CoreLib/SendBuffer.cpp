#include "pch.h"
#include "SendBuffer.h"

#include <cstring>

namespace ServerCore
{
    SendBuffer::SendBuffer(uint size)
        : _buffer(size)
    {
    }

    bool SendBuffer::CopyData(const void* data, uint len)
    {
        if (_closed || data == nullptr || len == 0)
            return false;

        if (len > FreeSize())
            return false;

        std::memcpy(_buffer.data() + _writePos, data, len);

        _writePos += len;

        return true;
    }

    bool SendBuffer::Close(uint writeSize) noexcept
    {
        if (_closed)
            return false;

        if (writeSize == 0 ||
            writeSize < _writePos ||
            writeSize > Capacity())
        {
            return false;
        }

        _writePos = writeSize;
        _closed = true;

        return true;
    }
}