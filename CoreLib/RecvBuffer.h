#pragma once
#include "Types.h"
#include <vector>

using std::vector;

namespace ServerCore
{
	// 비동기 수신 작업 중에는 Buffer를 변경하지 않는다.
	// Recv Pipeline의 처리 권한을 가진 스레드만 접근한다.
	class RecvBuffer
	{
		enum { BUFFER_COUNT = 1 };

	public:
		explicit RecvBuffer(int bufferSize);
		~RecvBuffer() = default;

#pragma region PreventCopyAndMove
		RecvBuffer(const RecvBuffer&) = delete;
		RecvBuffer& operator=(const RecvBuffer&) = delete;

		RecvBuffer(RecvBuffer&&) = delete;
		RecvBuffer& operator=(RecvBuffer&&) = delete;
#pragma endregion

		const BYTE* ReadPos() const noexcept { return _buffer.data() + _readPos; }
		BYTE* WritePos() noexcept { return _buffer.data() + _writePos; }
		int DataSize() const noexcept { return _writePos - _readPos; }
		int FreeSize() const noexcept { return _capacity - _writePos; }
		int Capacity() const noexcept { return _capacity; }

	public:
		bool OnRead(int numOfBytes) noexcept;
		bool OnWrite(int numOfBytes) noexcept;
		void Clean() noexcept;
		void Reset() noexcept;

	private:
		vector<BYTE> _buffer;
		int		_capacity = 0;
		int		_bufferSize = 0;

		int		_readPos = 0;
		int		_writePos = 0;
	};
}