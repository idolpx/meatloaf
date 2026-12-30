#pragma once

#include "esp_console.h"

#include "ConsoleCommandBase.h"

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "../../include/debug.h"

#include <functional>
#include <memory>
#include <string>

#define CONSOLE_UART        UART_NUM_0
#define MAX_READ_WAIT_TICKS 200

class Display;
class MSession;

namespace ESP32Console
{
    class Console
    {
    private:
        const char *prompt_ = "ESP32> ";
        const uint32_t task_priority_;
        const BaseType_t task_stack_size_;
        bool _initialized = false;

        const size_t max_cmdline_len_;
        const size_t max_cmdline_args_;

        volatile bool _exit_requested = false;

        uart_port_t uart_channel_;

        TaskHandle_t task_ = nullptr;

        //QueueHandle_t queue;
        //std::vector<std::string> queue_lines;
        static void repl_task(void *args);

        void beginCommon();
        std::string buildPrompt();
        bool readLine(const std::string &prompt, std::string &out);
        size_t _print_number(unsigned long n, uint8_t base);

    public:
        // Where the command currently being executed was submitted from.
        enum Origin { ORIGIN_NONE = 0, ORIGIN_SERIAL, ORIGIN_REMOTE };

    private:
        // Persistent command-executor task. All console commands run on its
        // 16 KB stack (created once at boot while contiguous internal RAM is
        // guaranteed — task stacks cannot live in PSRAM). The REPL and TCP
        // session tasks are thin I/O shells that submit lines here and can
        // therefore use small stacks.
        // Executor stack sizes.  Measured high-water marks on the executor:
        // task entry 1.7 KB, help/ls on flash 2.5 KB, cd+ls on SD 3.2 KB, a
        // d64 image 3.8 KB, an HTTPS GET including the TLS handshake 4.4 KB
        // (mbedTLS buffers live in PSRAM), and AFP 9.3 KB -- afpfs-ng nests
        // three 768-byte AFP_MAX_PATH buffers per call and is the only path
        // that needs the big stack.  SMALL covers everything else with room
        // to spare, and an 8 KB block is far easier to find than a 16 KB one
        // on a fragmented internal heap.
        static constexpr uint32_t EXEC_STACK_SMALL = 8192;
        static constexpr uint32_t EXEC_STACK_DEEP  = 16384;

        TaskHandle_t exec_task_ = nullptr;
        uint32_t exec_stack_ = 0;                 // stack size of exec_task_, 0 if none
        SemaphoreHandle_t exec_mutex_ = nullptr;   // serializes submitters
        SemaphoreHandle_t exec_start_ = nullptr;   // command handed to worker
        SemaphoreHandle_t exec_done_  = nullptr;   // worker finished command
        SemaphoreHandle_t exec_users_mutex_ = nullptr; // protects refcount + task lifecycle
        int exec_users_ = 0;
        const char *exec_line_ = nullptr;
        std::function<void()> exec_fn_;    // set instead of exec_line_ by runOnExecutor()
        int exec_ret_ = 0;
        esp_err_t exec_err_ = ESP_OK;
        volatile Origin exec_origin_ = ORIGIN_NONE;
        static void exec_task_fn(void *args);

        // Creates the executor task, or grows it, so its stack is at least
        // `need` bytes. Returns false if that could not be arranged, in which
        // case any smaller task that already existed is left running so the
        // console stays usable.
        bool ensureExecTask(uint32_t need);

        // How much stack the given command line needs: DEEP when it or the
        // current working path names a URL scheme, SMALL otherwise. The
        // TARGET decides, not the command -- `ls` is 2.4 KB on flash and
        // 9.3 KB inside an AFP volume.
        uint32_t execStackFor(const char *line) const;

        // Find-or-register the SessionBroker session that idle-frees the
        // executor task; returns it with its activity timestamp refreshed.
        std::shared_ptr<MSession> execSessionTouch();

    public:
        /**
         * @brief Create a new ESP32Console with the default parameters.
         * The REPL task only reads lines — commands run on the executor
         * task's 16 KB stack — so 6 KB is enough here.
         */
        Console(const uint32_t task_stack_size = 6144, const BaseType_t task_priority = 4, int max_cmdline_len = 256, int max_cmdline_args = 8) : task_priority_(task_priority), task_stack_size_(task_stack_size), max_cmdline_len_(max_cmdline_len), max_cmdline_args_(max_cmdline_args)
        {
            //queue = xQueueCreate( 10, sizeof( int ) );
        };

        ~Console()
        {
            if (task_ != nullptr)
                vTaskDelete(task_);
            end();
        }

        /**
         * @brief Register the given command, using the raw ESP-IDF structure.
         *
         * @param cmd The command that should be registered
         * @return Return true, if the registration was successfull, false if not.
         */
        bool registerCommand(const esp_console_cmd_t *cmd);

        /**
         * @brief Register the given command
         *
         * @param cmd The command that should be registered
         * @return true If the command was registered successful.
         * @return false If the command was not registered because of an error.
         */
        bool registerCommand(const ConsoleCommandBase &cmd);

        /**
         * @brief Registers the given command
         *
         * @param command The name under which the command can be called (e.g. "ls"). Must not contain spaces.
         * @param func A pointer to the function which should be run, when this command is called
         * @param help A text shown in output of "help" command describing this command. When empty it is not shown in help.
         * @param hint A text describing the usage of the command in help output
         * @return true If the command was registered successful.
         * @return false If the command was not registered because of an error.
         */
        bool registerCommand(const char *command, esp_console_cmd_func_t func, const char *help, const char *hint = "");

        void registerCoreCommands();

        void registerSystemCommands();

        void registerDisplayCommands(Display &display);
        void registerPS2Commands();

        void registerIECCommands();

        void registerNetworkCommands();

        void registerVFSCommands(Display &display);

        void registerGPIOCommands();

        void registerXFERCommands();

        /**
         * @brief Set the command prompt. Default is "ESP32>".
         *
         * @param prompt
         */
        void setPrompt(const char *prompt) { prompt_ = prompt; };

        /**
         * @brief Starts the console. Similar to the Serial.begin() function
         * 
         * @param baud The baud rate with which the console should work. Recommended: 115200
         * @param rxPin The pin to use for RX
         * @param txPin The pin to use for TX
         * @param channel The number of the UART to use
         */
        void begin(int baud, int rxPin = -1, int txPin = -1, uart_port_t channel = UART_NUM_0);

        /**
         * @brief Create the persistent serial-console task (once, at boot).
         * It sleeps until the first byte arrives, runs the REPL loop, and
         * goes dormant again on "exit". The task is never re-created, so
         * activation cannot fail on stack allocation.
         */
        void startOnDemand();

        /**
         * @brief Alias for startOnDemand() (same persistent task).
         */
        void startRepl();

        /**
         * @brief Ask the running REPL loop to go dormant after the current
         * command. The next byte of console input reactivates it.
         */
        void requestExit() { _exit_requested = true; }

        /**
         * @brief True when called from the REPL task itself (e.g. to let the
         * "exit" command distinguish serial REPL from TCP session context).
         */
        bool inReplTask() const { return task_ != nullptr && task_ == xTaskGetCurrentTaskHandle(); }

        /**
         * @brief Run a command line on the executor task and wait for it to
         * finish. Serializes commands from all consoles (serial/TCP/WS).
         */
        esp_err_t runCommand(const char *line, int *ret, Origin origin);

        /**
         * @brief Run an arbitrary function on the executor task's 16 KB
         * stack and wait for it to finish. For system code that needs the
         * same deep-stack headroom console commands get (e.g. constructing
         * a network MFile chain) without registering a fake command or
         * paying for a dedicated task. Caller must bracket the call with
         * execAcquire()/execRelease() so the executor task exists.
         */
        esp_err_t runOnExecutor(std::function<void()> fn);

        /**
         * @brief Refcounted executor lifecycle: a console session calls
         * execAcquire() when it becomes active (creating the 16 KB executor
         * task if needed) and execRelease() when it goes dormant (the task
         * is deleted when the last user releases, freeing its stack).
         */
        void execAcquire();
        void execRelease();

        /**
         * @brief Free the executor task after idle timeout. Called by the
         * ConsoleExecMSession registered with SessionBroker when the session
         * has seen no commands for 3 minutes; runCommand() re-creates the
         * task on the next command. Safe to call while a command is queued —
         * it waits out any in-flight command via exec_mutex_.
         */
        void execIdleFree();

        /**
         * @brief Origin of the command currently executing on the executor
         * task (e.g. lets "exit" distinguish serial REPL from TCP session).
         */
        Origin execOrigin() const { return exec_origin_; }

        void end();

        void execute(const char *command);

        // Called by the TCP server when a client connects / disconnects.
        // Installs (or removes) the stdout tee that mirrors all output to TCP.
        void tcpBegin();
        void tcpEnd();


        size_t write(uint8_t);
        size_t write(const uint8_t *buffer, size_t size);
        size_t write(const char *s);
    
        size_t write(unsigned long n) { return write((uint8_t)n); };
        size_t write(long n) { return write((uint8_t)n); };
        size_t write(unsigned int n) { return write((uint8_t)n); };
        size_t write(int n) { return write((uint8_t)n); };

        size_t lprint(const char *str);
        size_t lprint(const std::string &str);

        // While quiet, everything sent through this object (Debug_printv,
        // Serial.printf, ...) is dropped, whichever task sends it. "tx" and
        // "rx" use it so log lines cannot land in a file transfer; they write
        // their own protocol straight to stdout.
        void setQuiet(bool quiet) { _quiet = quiet; }
        bool isQuiet() const { return _quiet; }
    private:
        volatile bool _quiet = false;
    public:

        size_t printf(const char *format, ...);

        //size_t println(const char *format, ...);
        size_t println(const char *str);
        size_t println() { return print("\r\n"); };
        size_t println(std::string str);
        size_t println(int num, int base = 10);

        //size_t print(const char *format, ...);
        size_t print(const char *str);
        size_t print(const std::string &str);
        size_t print(int n, int base = 10);
        size_t print(unsigned int n, int base = 10);
        size_t print(long n, int base = 10);
        size_t print(unsigned long n, int base = 10);
    };
};

extern ESP32Console::Console console;