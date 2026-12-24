#pragma once

#include "Types.h"

#include <vector>

namespace ServerCore
{
    // Close 이후 데이터를 변경하지 않는다.
    // 작성이 완료된 Buffer만 다른 스레드에 공개한다.
    class SendBuffer
    {
    public:
        explicit SendBuffer(uint size);
        ~SendBuffer() = default;

#pragma region PreventCopyAndMove
		SendBuffer(const SendBuffer&) = delete;
		SendBuffer& operator=(const SendBuffer&) = delete;
        
		SendBuffer(SendBuffer&&) = delete;
		SendBuffer& operator=(SendBuffer&&) = delete;
#pragma endregion

        const BYTE* Data() const noexcept { return _buffer.data(); }

        BYTE* WritePos() noexcept
        {
            if (_closed || FreeSize() == 0)
                return nullptr;

            return _buffer.data() + _writePos;
        }

        uint WriteSize() const noexcept { return _writePos; }

        uint Capacity() const noexcept { return static_cast<uint>(_buffer.size()); }

        uint FreeSize() const noexcept { return Capacity() - _writePos; }

        bool IsClosed() const noexcept { return _closed; }

        bool CopyData(const void* data, uint len);
        bool Close(uint writeSize) noexcept;

    private:
        std::vector<BYTE> _buffer;

        uint _writePos = 0;
        bool _closed = false;
    };
}