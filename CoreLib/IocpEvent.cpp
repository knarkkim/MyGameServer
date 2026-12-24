#include "pch.h"
#include "IocpEvent.h"
#include "SendBuffer.h" // 추가: SendBuffer의 완전한 정의 필요

#include <algorithm>
#include <limits>
#include <exception>

namespace ServerCore
{
	IocpEvent::IocpEvent(EventType type) : _eventType(type)
	{
		Init();
	}

	/// <summary>
	/// Overlapped 값만 초기화 할것.
	/// </summary>
	void IocpEvent::Init()
	{
		OVERLAPPED::hEvent = 0;
		OVERLAPPED::Internal = 0;
		OVERLAPPED::InternalHigh = 0;
		OVERLAPPED::Offset = 0;
		OVERLAPPED::OffsetHigh = 0;
	}

	std::string_view IocpEvent::GetEventTypeString() const
	{
		switch (_eventType)
		{
		case ServerCore::EventType::Connect: return "Connect";
			break;
		case ServerCore::EventType::Disconnect: return "Disconnect";
			break;
		case ServerCore::EventType::Accept: return "Accept";
			break;
		case ServerCore::EventType::Recv: return "Recv";
			break;
		case ServerCore::EventType::Send: return "Send";
			break;
		default: return "UNKNOWN";
			break;
		}
	}

	void SendEvent::AddBuffer(SendBufferRef sendBuffer)
	{
		if (!sendBuffer ||
			!sendBuffer->IsClosed() ||
			sendBuffer->WriteSize() == 0)
		{
			ASSERT(false && "Invalid send buffer.");
			std::terminate();
		}

		_sendBuffers.push_back(
			SendBufferEntry
			{
				std::move(sendBuffer),
				0
			});
	}

	bool SendEvent::ProcessSend(int numOfBytes)
	{
		if (numOfBytes <= 0 || _sendBuffers.empty()) {
			return false;
		}

		UINT64 totalRemainingBytes = 0;

		for (const auto& sendBuffer : _sendBuffers)
		{
			if (!sendBuffer.buffer || !sendBuffer.buffer->IsClosed())
			{
				return false;
			}

			const uint writeSize = sendBuffer.buffer->WriteSize();

			if (sendBuffer.offset >= writeSize)
				return false;

			totalRemainingBytes += writeSize - sendBuffer.offset;
		}

		if (static_cast<UINT64>(numOfBytes) > totalRemainingBytes) {
			return false;
		}

		uint remainingBytes = static_cast<uint>(numOfBytes);
		size_t completedCount = 0;

		for (auto& sendBuffer : _sendBuffers)
		{
			if (remainingBytes == 0)
				break;

			const uint writeSize = sendBuffer.buffer->WriteSize();

			const uint bufferRemaining = writeSize - sendBuffer.offset;

			const uint sentBytes = std::min(remainingBytes, bufferRemaining);

			sendBuffer.offset += sentBytes;
			remainingBytes -= sentBytes;

			if (sendBuffer.offset == writeSize)
				++completedCount;
			else
				break;
		}

		if (completedCount > 0)
		{
			_sendBuffers.erase(
				_sendBuffers.begin(),
				_sendBuffers.begin() + completedCount);
		}

		ASSERT(remainingBytes == 0);

		return true;
	}

	bool SendEvent::BuildWsabufs(WSABUF* buffers, size_t capacity, DWORD& bufferCount) const noexcept
	{
		bufferCount = 0;

		if (!buffers ||
			_sendBuffers.empty() ||
			_sendBuffers.size() > capacity)
		{
			return false;
		}

		UINT64 totalBytes = 0;

		for (const auto& entry : _sendBuffers)
		{
			if (!entry.buffer ||
				!entry.buffer->IsClosed())
			{
				return false;
			}

			const uint writeSize =
				entry.buffer->WriteSize();

			if (entry.offset >= writeSize)
				return false;

			totalBytes += writeSize - entry.offset;

			if (totalBytes >
				static_cast<UINT64>(
					(std::numeric_limits<int>::max)()))
			{
				return false;
			}
		}

		for (const auto& entry : _sendBuffers)
		{
			const BYTE* data =
				entry.buffer->Data() + entry.offset;

			const uint remainingSize =
				entry.buffer->WriteSize() - entry.offset;

			WSABUF& wsaBuffer = buffers[bufferCount++];

			wsaBuffer.buf = reinterpret_cast<char*>(
				const_cast<BYTE*>(data));

			wsaBuffer.len =
				static_cast<ULONG>(remainingSize);
		}

		return true;
	}
}