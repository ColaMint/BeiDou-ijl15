#include "../ezorsia/stdafx.h"
#include "../ezorsia/PacketDiagnostics.h"

#include <cassert>
#include <stdexcept>

// 使用客户端的固定内存布局，避免测试进程调用游戏分配器。
struct TestPacket {
    int loopback = 0;
    int state = 0;
    unsigned char* data = nullptr;
    unsigned short length = 0;
    unsigned short sequence = 0;
    unsigned short dataLength = 0;
    unsigned short padding = 0;
    size_t offset = 0;
};
static_assert(sizeof(TestPacket) == 0x18);
static_assert(offsetof(TestPacket, offset) == 0x14);

struct PacketBuffer {
    explicit PacketBuffer(size_t count) : storage(sizeof(size_t) + count) {
        memcpy(storage.data(), &count, sizeof(count));
    }
    unsigned char* Data() { return storage.data() + sizeof(size_t); }
    std::vector<unsigned char> storage;
};

std::string ReadLog(bool repeat = true) {
    char directory[MAX_PATH]{};
    char path[MAX_PATH]{};
    assert(GetTempPathA(ARRAYSIZE(directory), directory));
    assert(GetTempFileNameA(directory, "pkt", 0, path));
    HANDLE file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    assert(file != INVALID_HANDLE_VALUE);
    PacketDiagnostics::WriteLastReceivedPacket(file, repeat);
    const DWORD length = GetFileSize(file, nullptr);
    assert(length != INVALID_FILE_SIZE);
    std::string output(length, '\0');
    assert(SetFilePointer(file, 0, nullptr, FILE_BEGIN) != INVALID_SET_FILE_POINTER);
    DWORD read = 0;
    assert(ReadFile(file, output.data(), length, &read, nullptr));
    assert(read == length);
    CloseHandle(file);
    return output;
}

int main() {
    PacketDiagnostics::SetEnabled(false);
    {
        PacketDiagnostics::DispatchScope ignored(reinterpret_cast<CInPacket*>(1));
        assert(ReadLog().find("none captured") != std::string::npos);
    }
    PacketDiagnostics::SetEnabled(true);

    PacketBuffer buffer(12);
    const unsigned char bytes[] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEF, 0, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    memcpy(buffer.Data(), bytes, sizeof(bytes));
    TestPacket packet;
    packet.data = buffer.Data();
    packet.length = sizeof(bytes);
    packet.offset = 4;
    {
        SetLastError(10035);
        PacketDiagnostics::DispatchScope scope(reinterpret_cast<CInPacket*>(&packet));
        assert(GetLastError() == 10035);
        assert(packet.offset == 4);
        packet.offset = 9;
        memset(buffer.Data(), 0xCC, sizeof(bytes));
        const std::string log = ReadLog();
        assert(log.find("opcode: 0x00EF") != std::string::npos);
        assert(log.find("active=yes") != std::string::npos);
        assert(log.find("consumed=5 remaining=3") != std::string::npos);
        assert(log.find("EF 00 11 22 33 44 55 66") != std::string::npos);
        assert(log.find("AA BB CC DD") == std::string::npos);
        assert(ReadLog(false).find("already logged") != std::string::npos);
    }
    assert(ReadLog().find("active=no") != std::string::npos);

    // 其他线程崩溃时只打印快照，不解引用收包线程上的包对象。
    std::string otherThread;
    HANDLE worker = CreateThread(nullptr, 0, [](void* value) -> DWORD {
        *static_cast<std::string*>(value) = ReadLog();
        return 0;
    }, &otherThread, 0, nullptr);
    assert(worker);
    assert(WaitForSingleObject(worker, INFINITE) == WAIT_OBJECT_0);
    CloseHandle(worker);
    assert(otherThread.find("sameThread=no active=no") != std::string::npos);

    // C++ 异常展开后，仍可读取已复制的包，不能保留失效的活动指针。
    try {
        PacketDiagnostics::DispatchScope scope(reinterpret_cast<CInPacket*>(&packet));
        throw std::runtime_error("test");
    } catch (const std::runtime_error&) {
        assert(ReadLog().find("active=no") != std::string::npos);
    }

    packet.offset = packet.length + 1;
    {
        PacketDiagnostics::DispatchScope scope(reinterpret_cast<CInPacket*>(&packet));
        assert(ReadLog().find("invalid packet bounds") != std::string::npos);
    }
    {
        PacketDiagnostics::DispatchScope scope(nullptr);
        assert(ReadLog().find("null packet") != std::string::npos);
    }
    {
        PacketDiagnostics::DispatchScope scope(reinterpret_cast<CInPacket*>(1));
        assert(ReadLog().find("unreadable packet memory") != std::string::npos);
    }

    // 登录故障注入只有两个零字节；opcode 0 必须与“操作码不可读”区分。
    buffer.Data()[0] = 0;
    buffer.Data()[1] = 0;
    packet.length = 2;
    packet.offset = 0;
    {
        PacketDiagnostics::DispatchScope scope(reinterpret_cast<CInPacket*>(&packet));
        packet.offset = 2;
        const std::string log = ReadLog();
        assert(log.find("opcode: 0x0000") != std::string::npos);
        assert(log.find("consumed=2 remaining=0") != std::string::npos);
        assert(log.find("0000: 00 00") != std::string::npos);
    }

    PacketBuffer large(65535);
    memset(large.Data(), 0x5A, 65535);
    large.Data()[0] = 0xF1;
    large.Data()[1] = 0;
    packet.data = large.Data();
    packet.length = 65535;
    packet.offset = 0;
    {
        PacketDiagnostics::DispatchScope scope(reinterpret_cast<CInPacket*>(&packet));
        const std::string log = ReadLog();
        assert(log.find("capturedBytes=65535") != std::string::npos);
        assert(log.find("FFF0: ") != std::string::npos);
        assert(log.find("opcode: 0x00F1") != std::string::npos);
    }
    puts("Packet diagnostics native checks passed");
}
