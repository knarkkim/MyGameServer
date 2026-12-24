#include "pch.h"
#include "RecvBuffer.h"

#include <cstring>
#include <limits>
#include <stdexcept>

namespace ServerCore
{

	RecvBuffer::RecvBuffer(int bufferSize)
		:_bufferSize(bufferSize)
	{
		if (bufferSize <= 0 ||
			bufferSize > (std::numeric_limits<int>::max)() / BUFFER_COUNT)
		{
			throw std::invalid_argument("Invalid RecvBuffer size.");
		}

		_capacity = _bufferSize * BUFFER_COUNT;
		_buffer.resize(_capacity);
	}

	bool RecvBuffer::OnRead(int numOfBytes) noexcept
	{
		if (numOfBytes < 0 || numOfBytes > DataSize())
			return false;

		_readPos += numOfBytes;
		return true;
	}

	bool RecvBuffer::OnWrite(int numOfBytes) noexcept
	{
		if (numOfBytes < 0 || numOfBytes > FreeSize())
			return false;

		_writePos += numOfBytes;
		return true;
	}

	void RecvBuffer::Clean() noexcept
	{
		int dataSize = DataSize();
		if (dataSize == 0)
		{
			Reset();
			return;
		}

		if (_readPos == 0 || _bufferSize < FreeSize())
		{
			return;
		}

		std::memmove(_buffer.data(), ReadPos(), static_cast<size_t>(dataSize));

		_readPos = 0;
		_writePos = dataSize;
	}

	void RecvBuffer::Reset() noexcept
	{
		_readPos = 0;
		_writePos = 0;
	}
}