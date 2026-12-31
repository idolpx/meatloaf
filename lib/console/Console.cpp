#include "Console.h"

#include <fcntl.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

#include "Commands/CoreCommands.h"
#include "Commands/DisplayCommands.h"
#include "Commands/PS2Commands.h"
#include "Commands/SystemCommands.h"
#include "Commands/IECCommands.h"
#include "Commands/NetworkCommands.h"
#include "Commands/AICommands.h"
#include "Commands/VFSCommands.h"
#include "Commands/GPIOCommands.h"
#include "Commands/XFERCommands.h"
#include "Commands/GOCartCommands.h"
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#ifdef CONFIG_IDF_TARGET_ESP32S3
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#endif
#include "Helpers/PWDHelpers.h"
#include "Helpers/InputParser.h"

#include "../../include/debug.h"
#include "string_utils.h"
#include "console_settings.h"

#include "meat_session.h"

#include "tcpsvr.h"
#include "mlConfig.h"
#include "Esp.h"
#include "console_baud.h"
#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "../meatloaf/network/ai/ai_provider.h"
#endif

#ifdef ENABLE_MODEM
#include <memory>
#include "console_rawio.h"
#include "../modem/modem.h"
#include "../modem/modem_port.h"
#endif

// Defined in SystemCommands.cpp; do_reboot() below needs ESP.restart().
extern EspClass ESP;

ESP32Console::Console console;

// "reboot" must work even when the executor can't be created (memory
// pressure) or is busy — same reasoning as "exit" below. Executes
// immediately in the calling shell task rather than being submitted to
// console_exec.
static void do_reboot()
{
    printf("Saving configuration...\r\n");
    mlConfig.save();
    printf("Rebooting...\r\n");
    ESP.restart();
}

// SessionBroker entry that frees the 16 KB console executor task after
// 3 minutes without a command. Keep-alive is disabled (nothing to ping);
// the broker's service task disposes the session once it has been idle
// past its grace period, and disconnect() tears the task down. The next
// runCommand() re-creates both the task and the session.
class ConsoleExecMSession : public MSession {
public:
    static constexpr uint32_t IDLE_TIMEOUT_MS = 3 * 60 * 1000;
    static const char* sessionKey() { return "console://exec:0"; }

    ConsoleExecMSession(ESP32Console::Console* c)
        : MSession(sessionKey(), "exec", 0), console_(c)
    {
        keep_alive_interval = 0;
        setIdleGracePeriod(IDLE_TIMEOUT_MS);
        connected = true;
    }

    ~ConsoleExecMSession() { disconnect(); }

    bool connect() override { connected = true; return true; }
    bool keep_alive() override { return true; }

    void disconnect() override {
        if (!connected) return;
        connected = false;
        console_->execIdleFree();
    }

private:
    ESP32Console::Console* console_;
};

#ifdef ENABLE_CONSOLE_TCP
// Tee FILE* installed on the TCP task's stdout for the duration of a client
// session. Non-null means a client is connected and all stdout writes go to
// both UART (via _tee_orig) and TCP (via tcp_server.send).
static FILE *_tee      = nullptr;
static FILE *_tee_orig = nullptr;

static ssize_t _stdout_tee_write(void *cookie, const char *buf, size_t n)
{
    fwrite(buf, 1, n, (FILE *)cookie);
    tcp_server.send(std::string(buf, n));
    return (ssize_t)n;
}
static cookie_io_functions_t _stdout_tee_fns = {
    .read = nullptr, .write = _stdout_tee_write, .seek = nullptr, .close = nullptr
};
#endif

using namespace ESP32Console::Commands;

namespace ESP32Console
{
#ifdef ENABLE_MODEM
    // Runs one console's side of a modem session. The shell task stays the sole
    // reader and writer of its own fd and pumps bytes to and from the modem task
    // through a ModemPort. Two tasks on one fd is the condition behind the NFS
    // 0x6400 heap corruption; see modem_port.h.
    static void modem_shell_pump(Console::Origin origin)
    {
        if (!modem.isRunning())
        {
            ::printf("modem: not running\r\n");
            return;
        }

        ModemPort port;
        if (!port.begin())
        {
            ::printf("modem: could not allocate port buffers\r\n");
            return;
        }

        if (!modem.attach(&port))
        {
            ::printf("modem: no free port (in use from another console)\r\n");
            return;
        }
        port.setAttached(true);

        // Raw byte mode for the session: the console driver's interactive
        // line-end translation (RX CR -> LF, TX LF -> CRLF) corrupts a BBS
        // stream, and the modem emits its own S3/S4 terminators. It configures
        // the UART, so it is meaningful only for a serial session -- applying
        // it for a TCP one would reconfigure the serial console out from under
        // whoever is sitting at it, including another modem session.
        std::unique_ptr<ConsoleRawIOGuard> raw_guard;
        if (origin == Console::ORIGIN_SERIAL)
            raw_guard.reset(new ConsoleRawIOGuard());

        ::printf("\r\nModem mode. AT+SHELL to return.\r\n");

        // One writer for both the loop and the post-loop drain. The origin
        // decides the transport; the modem task never touches either.
        auto drainTx = [&](void) -> size_t {
            uint8_t out[128];
            size_t n = port.popTx(out, sizeof(out), 20);
            if (n > 0)
            {
                if (origin == Console::ORIGIN_SERIAL)
                {
                    fwrite(out, 1, n, stdout);
                    fflush(stdout);
                }
#ifdef ENABLE_CONSOLE_TCP
                else
                {
                    tcp_server.send(std::string((const char *)out, n));
                }
#endif
            }
            return n;
        };

        while (port.attached() && modem.isRunning())
        {
            // Modem -> terminal.
            drainTx();

            // An AT+IPR could not switch the line itself -- its reply was still
            // in the port's buffer. It is on the wire now, so this is the first
            // safe moment. A no-op on every other pass.
            ESP32Console::consoleBaudApplyPending();

            // Terminal -> modem. Serial reads its own fd here; a TCP session's
            // bytes arrive via TCPServer::modemFeed() from session_task(), which
            // must stay the only reader of that socket.
            uint8_t in[64];
            size_t got = 0;
            if (origin == Console::ORIGIN_SERIAL)
            {
                int fd = fileno(stdin);
                int fl = fcntl(fd, F_GETFL, 0);
                fcntl(fd, F_SETFL, fl | O_NONBLOCK);
                while (got < sizeof(in))
                {
                    int c = fgetc(stdin);
                    if (c == EOF)
                        break;
                    in[got++] = (uint8_t)c;
                }
                fcntl(fd, F_SETFL, fl);
                // A transport that signals "no data" with a 0-byte read would
                // leave newlib's sticky EOF flag set and wedge every later
                // fgetc. ESP-IDF's VFS returns -1/EWOULDBLOCK here, which sets
                // the error flag instead, but clearing costs nothing and makes
                // the loop independent of that detail.
                clearerr(stdin);
            }
#ifdef ENABLE_CONSOLE_TCP
            else
            {
                // Read the client socket directly. session_task() is parked
                // inside console.execute() for as long as this loop runs, so
                // it is not reading the socket and cannot hand bytes over --
                // anything that relied on it to do so could never run at all.
                got = TCPServer::modemRecv(in, sizeof(in));
            }
#endif
            if (got > 0)
                port.pushRx(in, got, 100);
        }

        // The loop can exit with an AT+IPR's own reply still in the port:
        // "AT+IPR=2400+SHELL" is a single line, and the SHELL detaches before
        // the pump gets another pass. Drain what is left, then apply. Without
        // this the pending rate outlives the session that asked for it and
        // lands on whichever session next runs this pump -- which never asked.
        // The port is not yet detached here, so bound the drain rather than
        // trusting it to run dry.
        for (int i = 0; i < 64 && drainTx() > 0; ++i)
            ;
        ESP32Console::consoleBaudApplyPending();

        // Same ordering rule for the modem task: detach() takes the Modem
        // mutex, so it waits out any in-flight broadcast()/toAttached() before
        // the slot is cleared. end() may only run once that has returned.
        modem.detach(&port);
        port.end();
        ::printf("\r\nModem mode exited.\r\n");
    }
#endif // ENABLE_MODEM

    /**
     * @brief Register the given command, using the raw ESP-IDF structure.
     *
     * @param cmd The command that should be registered
     * @return Return true, if the registration was successfull, false if not.
     */
    bool Console::registerCommand(const esp_console_cmd_t *cmd)
    {
        //Debug_printv("Registering new command %s", cmd->command);

        auto code = esp_console_cmd_register(cmd);
        if (code != ESP_OK)
        {
            Debug_printv("Error registering command (Reason %s)", esp_err_to_name(code));
            return false;
        }

        return true;
    }

    /**
     * @brief Register the given command
     *
     * @param cmd The command that should be registered
     * @return true If the command was registered successful.
     * @return false If the command was not registered because of an error.
     */
    bool Console::registerCommand(const ConsoleCommandBase &cmd)
    {
        auto c = cmd.toCommandStruct();
        return registerCommand(&c);
    }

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
    bool Console::registerCommand(const char *command, esp_console_cmd_func_t func, const char *help, const char *hint)
    {
        const esp_console_cmd_t cmd = {
            .command = command,
            .help = help,
            .hint = hint,
            .func = func,
            .argtable = nullptr
        };

        return registerCommand(&cmd);
    };

    void Console::registerCoreCommands()
    {
        registerCommand(getClearCommand());
        registerCommand(getEchoCommand());
        registerCommand(getEnvCommand());
        registerCommand(getDeclareCommand());
        registerCommand(getRunCommand());
        registerCommand(getBaudCommand());
        registerCommand(getRebootCommand());
        registerCommand(getExitCommand());
    }

    void Console::registerSystemCommands()
    {
        registerCommand(getSysInfoCommand());
        registerCommand(getMemInfoCommand());
        registerCommand(getTaskInfoCommand());
        registerCommand(getDateCommand());
        registerCommand(getConfigCommand());
    }

    void Console::registerDisplayCommands(Display &display)
    {
#ifdef ENABLE_DISPLAY
        registerCommand(getLEDCommand(display));
        registerCommand(getShowCommand());
#endif
    }

    void Console::registerPS2Commands()
    {
        registerCommand(getPS2Command());
    }

    void Console::registerIECCommands()
    {
        registerCommand(getIECCommand());
        registerCommand(getUseCommand());
        registerCommand(getExecCommand());
        registerCommand(getOpenCommand());
        registerCommand(getReadCommand());
        registerCommand(getWriteCommand());
        registerCommand(getCloseCommand());
        registerCommand(getChannelsCommand());
    }

    void ESP32Console::Console::registerNetworkCommands()
    {
        registerCommand(getPingCommand());
        registerCommand(getIfconfigCommand());
        registerCommand(getNetstatCommand());
        registerCommand(getScanCommand());
        registerCommand(getConnectCommand());
        registerCommand(getDisconnectCommand());
        registerCommand(getWiFiCommand());
#ifndef MIN_CONFIG
        registerCommand(getWsCommand());
#endif
#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE
        registerCommand(getAICommand());
#endif
    }

    void Console::registerVFSCommands(Display &display)
    {
        registerCommand(getDFCommand());
        registerCommand(getCatCommand());
        registerCommand(getHexCommand());
        registerCommand(getCDCommand());
        registerCommand(getPWDCommand());
        registerCommand(getLsCommand());
        registerCommand(getPartitionCommand());
        registerCommand(getMvCommand());
        registerCommand(getCPCommand());
        registerCommand(getLnCommand());
        registerCommand(getRMCommand());
        registerCommand(getRMDirCommand());
        registerCommand(getMKDirCommand());
        registerCommand(getEditCommand());
        registerCommand(getMountCommand());
        registerCommand(getAuthCommand());
        registerCommand(getWgetCommand(display));
        registerCommand(getUpdateCommand());
        registerCommand(getEnableCommand());
        registerCommand(getDisableCommand());
#ifndef MIN_CONFIG
        registerCommand(getGzipCommand());
        registerCommand(getUnzipxCommand());
#endif
#ifdef SD_CARD
        registerCommand(getFormatSDCommand());
#ifndef DISABLE_LOCATEDB
        registerCommand(getUpdatedbCommand());
        registerCommand(getLocateCommand());
#endif
#endif
    }

    void Console::registerGPIOCommands()
    {
        registerCommand(getPinModeCommand());
        registerCommand(getDigitalReadCommand());
        registerCommand(getDigitalWriteCommand());
        registerCommand(getAnalogReadCommand());
    }

    void Console::registerXFERCommands()
    {
        registerCommand(getRXCommand());
        registerCommand(getTXCommand());
#ifdef PIN_GOCART_CS
        registerCommand(getGOCartCommand());
#endif
    }


    void Console::beginCommon()
    {
        // Nothing configures linenoise here: the REPL reads its own lines
        // (Console::readLine) and never calls linenoise(), so its line editor,
        // history, completion and hints are all unreachable.

        // Register core commands like echo
        esp_console_register_help_command();
        registerCoreCommands();
    }

    // Line input for the serial REPL: prompt, echo, backspace, enter. This is
    // deliberately not linenoise. Its editor re-derives the cursor's row and
    // column from the prompt and buffer widths after every keystroke, which
    // misrenders once the prompt approaches the terminal width; its dumb-mode
    // fallback does no cursor arithmetic but types the tail of any escape
    // sequence into the buffer (an arrow key becomes a literal "[A") and, on a
    // read that returns 0 rather than an error — what a disconnected USB CDC or
    // USB-Serial-JTAG host produces — fills the line with a stale character and
    // submits it as a command. Nothing here moves the cursor, so terminal width
    // never enters into it, and a read that yields nothing ends the line.
    //
    // Given up against a full editor: history recall, tab completion, hints and
    // cursor movement within the line.
    //
    // Returns false when no line could be read; the caller backs off and
    // reprompts.
    bool Console::readLine(const std::string &prompt, std::string &out)
    {
        out.clear();

        fputs(prompt.c_str(), stdout);
        fflush(stdout);

        const int fd = fileno(stdin);
        while (out.length() + 1 < max_cmdline_len_)
        {
            char c;
            if (read(fd, &c, 1) != 1)
                return false;

            if (c == '\n')
                break;

            if (c == 0x7F || c == 0x08) // DEL / backspace
            {
                if (!out.empty())
                {
                    out.pop_back();
                    fputs("\b \b", stdout);
                    fflush(stdout);
                }
                continue;
            }

            if (c == 0x1B) // ESC: discard the escape sequence it introduces
            {
                char next;
                if (read(fd, &next, 1) != 1)
                    return false;
                if (next == '[') // CSI: parameter bytes, then a final byte
                {
                    char seq;
                    do
                    {
                        if (read(fd, &seq, 1) != 1)
                            return false;
                    } while (seq >= 0x30 && seq <= 0x3F);
                }
                else if (next == 'O') // SS3: one final byte
                {
                    char seq;
                    if (read(fd, &seq, 1) != 1)
                        return false;
                }
                continue;
            }

            if ((unsigned char)c < 0x20) // remaining control characters
                continue;

            out += c;
#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE
            fputc(aiHideKey(out).back(), stdout); // the key of "ai key" is not echoed
#else
            fputc(c, stdout);
#endif
            fflush(stdout);
        }

        // Too long: drop the rest, or it would run as the next command.
        if (out.length() + 1 >= max_cmdline_len_)
        {
            bool cut = false;
            char c;
            do
            {
                if (read(fd, &c, 1) != 1)
                    return false;
                cut = cut || (unsigned char)c >= 0x20;
            } while (c != '\n');
#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE
            if (cut && aiIsKeyLine(out)) // never save part of a key
            {
                fputs("\nLine too long, not run.", stdout);
                out.clear();
            }
#endif
        }

        // One '\n': the console's TX line-ending translation expands it to CRLF.
        fputc('\n', stdout);
        fflush(stdout);
        return true;
    }

    // Renders the prompt template for both the serial REPL and the TCP session.
    std::string Console::buildPrompt()
    {
        std::string p = prompt_;

        mstr::replaceAll(p, "%pwd%", getCurrentPathUrl());

        int dev = iecSelectedDeviceId();
        mstr::replaceAll(p, "%dev%", dev ? std::to_string(dev) + ":" : std::string());

        std::time_t current_time = std::time(nullptr);
        char time_buffer[11] = {};
        std::strftime(time_buffer, sizeof(time_buffer), "%I:%M:%S%p", std::localtime(&current_time));
        std::string time_str(time_buffer);
        time_str = time_str.substr(0, 9);
        mstr::toLower(time_str);
        mstr::replaceAll(p, "%time%", time_str);

        return p;
    }

    void Console::begin(int baud, int rxPin, int txPin, uart_port_t channel)
    {
        //Debug_printv("Initialize console");

        (void)rxPin;
        (void)txPin;
        (void)channel;

        // Use shared ESP-IDF style console setup for peripheral + stdio
        // behavior. The requested baud (DEBUG_SPEED) overrides the sdkconfig
        // CONFIG_ESP_CONSOLE_UART_BAUDRATE.
        initialize_console_peripheral(baud);

        // Initialize esp_console using the shared settings module.
        initialize_console_library();

        beginCommon();

        // The console (stdio, esp_console, commands) is usable now; the REPL
        // task itself is started separately via startRepl()/startOnDemand()
        // so its stack is not allocated until the console is actually used.
        _initialized = true;

        // Executor synchronization objects live forever (tiny); the 16 KB
        // executor task itself exists only while a console is active — see
        // execAcquire()/execRelease().
        exec_mutex_ = xSemaphoreCreateMutex();
        exec_start_ = xSemaphoreCreateBinary();
        exec_done_  = xSemaphoreCreateBinary();
        exec_users_mutex_ = xSemaphoreCreateMutex();
    }

    // Logged whenever console_exec task creation fails, so a repro shows
    // whether it's outright exhaustion or fragmentation (free vs. largest
    // contiguous block) — mirrors the diagnostics on the httpd task-create
    // failure path in web_server.cpp.
    static void log_exec_task_create_failure()
    {
        Debug_printv("Could not start console exec task! free_internal=%u largest_internal_block=%u",
                      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }

    uint32_t Console::execStackFor(const char *line) const
    {
        // A URL scheme in the command line, e.g. `cd afp://host/vol`.
        if (line != nullptr && strstr(line, "://") != nullptr)
            return EXEC_STACK_DEEP;

        // The channel commands move data through whatever stream the channel
        // holds, and `write 2 play youtu.be/<id>` has no scheme at all yet a
        // cold YouTube play on a tvOS Apple TV used ~11.9 KB.
        // `run` executes a script of such lines on this same stack.
        if (line != nullptr)
        {
            const char *w = line;
            while (*w == ' ' || *w == '\t') w++;
            size_t n = 0;
            while (w[n] && w[n] != ' ' && w[n] != '\t') n++;
            auto is = [&](const char *v) { return strlen(v) == n && strncmp(w, v, n) == 0; };
            if (is("write") || is("read") || is("open") || is("close") || is("run"))
                return EXEC_STACK_DEEP;
        }

        // ...or already standing in one, e.g. a bare `ls` inside an AFP
        // volume, which is the same command at four times the depth.
        std::string cwd = getCurrentPathUrl();
        if (cwd.find("://") != std::string::npos)
            return EXEC_STACK_DEEP;

        return EXEC_STACK_SMALL;
    }

    bool Console::ensureExecTask(uint32_t need)
    {
        // Caller must NOT hold exec_mutex_; this takes it to wait out any
        // in-flight command before swapping the task out from under it.
        xSemaphoreTake(exec_users_mutex_, portMAX_DELAY);

        if (exec_task_ != nullptr && exec_stack_ >= need)
        {
            xSemaphoreGive(exec_users_mutex_);
            return true;
        }

        if (exec_task_ != nullptr)
        {
            // Too small for what is about to run. Delete before creating, so
            // the two stacks are never allocated at once -- holding 8 KB
            // while asking for 16 KB is how this fails on a tight heap.
            xSemaphoreTake(exec_mutex_, portMAX_DELAY);
            vTaskDelete(exec_task_);
            exec_task_ = nullptr;
            exec_stack_ = 0;
            xSemaphoreGive(exec_mutex_);
            // vTaskDelete() hands the stack to the idle task to reclaim; without
            // yielding, the very next create can fail on memory that is already
            // free in all but bookkeeping.
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        if (xTaskCreatePinnedToCore(&Console::exec_task_fn, "console_exec", need, this, 5, &exec_task_, 0) == pdTRUE)
        {
            exec_stack_ = need;
            xSemaphoreGive(exec_users_mutex_);
            return true;
        }

        exec_task_ = nullptr;
        log_exec_task_create_failure();

        // Fall back to a small executor so the console keeps working: `meminfo`,
        // `reboot` and everything local still run, and only the command that
        // wanted the deep stack is refused.
        if (need > EXEC_STACK_SMALL &&
            xTaskCreatePinnedToCore(&Console::exec_task_fn, "console_exec", EXEC_STACK_SMALL, this, 5, &exec_task_, 0) == pdTRUE)
        {
            exec_stack_ = EXEC_STACK_SMALL;
        }
        else
        {
            exec_task_ = nullptr;
        }

        xSemaphoreGive(exec_users_mutex_);
        return false;
    }

    void Console::execAcquire()
    {
        // Only counts the session. The task itself is created by the first
        // command, at the size that command needs -- attaching a console is
        // not a reason to claim a big internal-DRAM stack.
        xSemaphoreTake(exec_users_mutex_, portMAX_DELAY);
        exec_users_++;
        xSemaphoreGive(exec_users_mutex_);
    }

    void Console::execRelease()
    {
        xSemaphoreTake(exec_users_mutex_, portMAX_DELAY);
        if (exec_users_ > 0 && --exec_users_ == 0 && exec_task_ != nullptr)
        {
            // Taking exec_mutex_ waits out any in-flight command; deleting
            // while holding it keeps runCommand() from submitting to a dead
            // task (it re-checks exec_task_ under the same mutex).
            xSemaphoreTake(exec_mutex_, portMAX_DELAY);
            vTaskDelete(exec_task_);
            exec_task_ = nullptr;
            exec_stack_ = 0;
            xSemaphoreGive(exec_mutex_);
        }
        xSemaphoreGive(exec_users_mutex_);
    }

    void Console::execIdleFree()
    {
        // Same teardown protocol as execRelease(), but leaves exec_users_
        // untouched: consoles may still be attached, just idle. The next
        // runCommand() re-creates the task via its late-creation retry.
        xSemaphoreTake(exec_users_mutex_, portMAX_DELAY);
        if (exec_task_ != nullptr)
        {
            xSemaphoreTake(exec_mutex_, portMAX_DELAY);
            vTaskDelete(exec_task_);
            exec_task_ = nullptr;
            exec_stack_ = 0;
            xSemaphoreGive(exec_mutex_);
            //Debug_printv("console exec task freed after idle timeout");
        }
        xSemaphoreGive(exec_users_mutex_);
    }

    std::shared_ptr<MSession> Console::execSessionTouch()
    {
        // find() refreshes the session's activity timestamp; register a new
        // session when the previous one was disposed by the idle timeout.
        auto session = SessionBroker::find<MSession>(ConsoleExecMSession::sessionKey());
        if (session == nullptr)
        {
            session = std::make_shared<ConsoleExecMSession>(this);
            SessionBroker::add(ConsoleExecMSession::sessionKey(), session);
        }
        return session;
    }

    void Console::exec_task_fn(void *args)
    {
        Console *c = static_cast<Console *>(args);

        while (true)
        {
            xSemaphoreTake(c->exec_start_, portMAX_DELAY);

            // stdio streams are per-task: the TCP stdout tee is installed on
            // the session task, not here. For remote-origin commands, adopt
            // the tee for the duration of the command so output reaches the
            // TCP client (and UART) exactly as it did when commands ran in
            // the session task itself.
            FILE *prev_stdout = stdout;
#ifdef ENABLE_CONSOLE_TCP
            if (c->exec_origin_ == ORIGIN_REMOTE && _tee != nullptr)
                stdout = _tee;
#endif

            if (c->exec_fn_)
            {
                c->exec_fn_();
                c->exec_err_ = ESP_OK;
                c->exec_ret_ = 0;
            }
            else
            {
                c->exec_err_ = esp_console_run(c->exec_line_, &c->exec_ret_);
            }

            fflush(stdout);
            stdout = prev_stdout;

            // Reset getopt state here rather than in the submitter so the
            // next command never sees a stale optind.
            optind = 0;
            xSemaphoreGive(c->exec_done_);
        }
    }

    esp_err_t Console::runCommand(const char *line, int *ret, Origin origin)
    {
        // Create the executor, or grow it, for what this command is about to
        // touch. Most commands need only EXEC_STACK_SMALL; a deep allocation
        // that fails leaves the small executor running, so the console stays
        // usable and only this command is refused.
        uint32_t need = execStackFor(line);
        if (exec_users_ > 0 && !ensureExecTask(need))
        {
            if (exec_task_ != nullptr)
            {
                ::printf("Not enough memory to run this command (needs %u bytes of stack)\r\n",
                         (unsigned)need);
                if (ret)
                    *ret = EXIT_FAILURE;
                return ESP_ERR_NO_MEM;
            }
            // No executor at all — fall through to the shared refusal below.
        }

        // Refresh the idle-timeout session and mark it busy for the duration
        // of the command so the broker never tears the task down mid-command.
        auto session = execSessionTouch();
        if (session)
            session->acquireIO();

        xSemaphoreTake(exec_mutex_, portMAX_DELAY);

        // Checked under exec_mutex_: execRelease() deletes the task while
        // holding this mutex, so the worker cannot vanish after this check.
        // Refuse rather than run inline — the submitting I/O shells have
        // small stacks and heavy commands would overflow them (the original
        // heap-corruption bug).
        if (exec_task_ == nullptr)
        {
            xSemaphoreGive(exec_mutex_);
            if (session)
                session->releaseIO();
            ::printf("Cannot execute command: console exec task not running\r\n");
            if (ret)
                *ret = EXIT_FAILURE;
            return ESP_FAIL;
        }

        exec_fn_ = nullptr;   // ensure exec_task_fn takes the esp_console_run() branch
        exec_line_ = line;
        exec_origin_ = origin;
        xSemaphoreGive(exec_start_);
        xSemaphoreTake(exec_done_, portMAX_DELAY);
        esp_err_t err = exec_err_;
        if (ret)
            *ret = exec_ret_;
        exec_origin_ = ORIGIN_NONE;
        xSemaphoreGive(exec_mutex_);
        if (session)
        {
            // Idle timeout counts from command completion, not submission
            session->updateActivity();
            session->releaseIO();
        }
        return err;
    }

    esp_err_t Console::runOnExecutor(std::function<void()> fn)
    {
        // Mirrors runCommand()'s submission choreography, but runs an
        // arbitrary function on the executor task instead of a parsed
        // command line. Always DEEP: the callers are system code doing
        // network MFile work (the boot-time network-drive restore), which is
        // the one path already known to need the full stack. Gated on
        // exec_users_ exactly as before, so a board with no console attached
        // still never creates the task.
        if (exec_users_ > 0)
            ensureExecTask(EXEC_STACK_DEEP);

        auto session = execSessionTouch();
        if (session)
            session->acquireIO();

        xSemaphoreTake(exec_mutex_, portMAX_DELAY);

        if (exec_task_ == nullptr)
        {
            xSemaphoreGive(exec_mutex_);
            if (session)
                session->releaseIO();
            return ESP_FAIL;
        }

        exec_line_ = nullptr;   // ensure exec_task_fn takes the exec_fn_ branch
        exec_fn_ = fn;
        exec_origin_ = ORIGIN_NONE;
        xSemaphoreGive(exec_start_);
        xSemaphoreTake(exec_done_, portMAX_DELAY);
        esp_err_t err = exec_err_;
        exec_fn_ = nullptr;
        xSemaphoreGive(exec_mutex_);
        if (session)
        {
            session->updateActivity();
            session->releaseIO();
        }
        return err;
    }

    void Console::startOnDemand()
    {
        if (!_initialized || task_ != nullptr)
            return;

        // One persistent serial-console task, created at boot: it sleeps in
        // fgetc() until a byte arrives, runs the REPL loop, and goes dormant
        // again on "exit". No task is ever created at activation time —
        // that allocation failed under heap fragmentation no matter how
        // small the stack (even 6 KB), because task stacks must be
        // contiguous internal DRAM.
        if (xTaskCreatePinnedToCore(&Console::repl_task, "console_repl", task_stack_size_, this, task_priority_, &task_, 0) != pdTRUE)
        {
            Debug_printv("Could not start console task!");
            task_ = nullptr;
        }
    }

    void Console::startRepl()
    {
        // Same persistent task; kept for call-site compatibility.
        startOnDemand();
    }

    static void resetAfterCommands()
    {
        //Reset all global states a command could change

        //Reset getopt parameters
        optind = 0;
    }

    void Console::repl_task(void *args)
    {
        Console &console = *(static_cast<Console *>(args));

        /* Change standard input and output of the task if the requested UART is
         * NOT the default one. This block will replace stdin, stdout and stderr.
         * We have to do this in the repl task (not in the begin, as these settings are only valid for the current task)
         */
        // if (console.uart_channel_ != CONFIG_ESP_CONSOLE_UART_NUM)
        // {
        //     char path[13] = {0};
        //     snprintf(path, 13, "/dev/uart/%1d", console.uart_channel_);

        //     stdin = fopen(path, "r");
        //     stdout = fopen(path, "w");
        //     stderr = stdout;
        // }

        //setvbuf(stdin, NULL, _IONBF, 0);

        /* This message shall be printed here and not earlier as the stdout
         * has just been set above. */
        // printf("\r\n"
        //        "Type 'help' to get the list of commands.\r\n"
        //        "Use UP/DOWN arrows to navigate through command history.\r\n"
        //        "Press TAB when typing command name to auto-complete.\r\n");

        // Do not force dumb mode here. On some USB monitor setups this causes
        // rapid empty reads and prompt flooding.

        // if (linenoiseIsDumbMode())
        // {
        //     printf("\r\n"
        //            "Your terminal application does not support escape sequences.\n\n"
        //            "Line editing and history features are disabled.\n\n"
        //            "On Windows, try using Putty instead.\r\n");
        // }

        // Keep stdin in blocking mode inside the REPL task to avoid a prompt spin
        // when USB CDC reconnects briefly return no data.
        int stdin_flags = fcntl(fileno(stdin), F_GETFL, 0);
        if (stdin_flags >= 0)
        {
            fcntl(fileno(stdin), F_SETFL, stdin_flags & ~O_NONBLOCK);
        }

        while (true)
        {
        // Dormant: wait for a byte on the console (usually ENTER; it is
        // consumed). The task persists here instead of being deleted and
        // re-created — activation can no longer fail on allocation.
        while (fgetc(stdin) == EOF)
        {
            vTaskDelay(pdMS_TO_TICKS(50));
        }

        // Session became active: bring up the shared command executor.
        console.execAcquire();

        while (true)
        {
            std::string prompt = console.buildPrompt();
            std::string raw_line;
            if (!console.readLine(prompt, raw_line))
            {
                // Avoid tight-looping when input is temporarily unavailable.
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
            // ESP_LINE_ENDINGS_CR maps both \r and \n to \n, so a \r\n terminal
            // leaves a second \n in the buffer after readLine consumes the first.
            // Drain it non-blocking to prevent a double prompt on the next call.
            {
                int fl = fcntl(fileno(stdin), F_GETFL, 0);
                fcntl(fileno(stdin), F_SETFL, fl | O_NONBLOCK);
                int ch = fgetc(stdin);
                fcntl(fileno(stdin), F_SETFL, fl);
                if (ch != '\n' && ch != EOF) ungetc(ch, stdin);
            }

            // Ignore empty/whitespace-only input lines.
            mstr::trim(raw_line);
            if (raw_line.empty())
                continue;

            // "reboot" must work even when the executor can't be created
            // (memory pressure) or is busy — handle it directly rather than
            // submitting a command. Never returns.
            if (raw_line == "reboot")
            {
                do_reboot();
            }

#ifdef SD_CARD
            // "updatedb stop" must work while a scan is running. The scan
            // occupies the executor, so submitting this as a command would
            // queue it behind the very thing it is meant to cancel. It only
            // sets a volatile flag the scan polls, so it is safe here.
            if (raw_line == "updatedb stop")
            {
                if (updatedb_request_stop())
                    ::printf("updatedb: stopping...\r\n");
                else
                    ::printf("updatedb: no scan in progress\r\n");
                continue;
            }
#endif

            // "exit" must work even when the executor can't be created
            // (memory pressure) — handle it without submitting a command.
            if (raw_line == "exit")
            {
                console._exit_requested = true;
                break;
            }

#ifdef ENABLE_MODEM
            // "at" enters modem mode. Intercepted as a raw line, before
            // esp_console_run()'s splitter: that splitter drops arguments past
            // CONSOLE_MAX_CMDLINE_ARGS and only strips a leading quote, so a
            // line like AT&S62=1DT"host:23" would not survive it.
            {
                std::string lowered = raw_line;
                mstr::toLower(lowered);
                if (lowered == "at")
                {
                    modem_shell_pump(ORIGIN_SERIAL);
                    continue;
                }
            }
#endif

            //Interpolate the input line
            std::string interpolated_line = interpolateLine(raw_line.c_str());

            /* Run the command on the shared executor task */
            int ret;
            esp_err_t err = console.runCommand(interpolated_line.c_str(), &ret, ORIGIN_SERIAL);

            //Reset global state
            resetAfterCommands();

            if (err == ESP_ERR_NOT_FOUND)
            {
                fprintf(stdout, "Unrecognized command\n");
            }
            else if (err == ESP_ERR_INVALID_ARG)
            {
                // command was empty
            }
            else if (err == ESP_OK && ret != ESP_OK)
            {
                fprintf(stdout, "Command returned non-zero error code: 0x%x (%s)\n", ret, esp_err_to_name(ret));
            }
            else if (err != ESP_OK)
            {
                fprintf(stdout, "Internal error: %s\n", esp_err_to_name(err));
            }
            if (console._exit_requested)
                break;
        }

        // "exit" was requested: go dormant (outer loop waits for the next
        // byte of console input). The task and its stack persist; the
        // shared executor is released (and freed if no other console holds it).
        console._exit_requested = false;
        console.execRelease();
        ::printf("Console deactivated. Press ENTER to reactivate.\r\n");
        }
    }

    void Console::end()
    {
        // what do we need to do when exiting?
    }

    void Console::tcpBegin()
    {
#ifdef ENABLE_CONSOLE_TCP
        if (_tee) return; // already active
        _tee_orig = stdout;
        FILE *tee = fopencookie(_tee_orig, "w", _stdout_tee_fns);
        if (tee) {
            setvbuf(tee, nullptr, _IONBF, 0);
            stdout = tee;
            _tee = tee;
        }
#endif
    }

    void Console::tcpEnd()
    {
#ifdef ENABLE_CONSOLE_TCP
        if (!_tee) return;
        fflush(_tee);
        stdout = _tee_orig;
        fclose(_tee);
        _tee      = nullptr;
        _tee_orig = nullptr;
#endif
    }

    void Console::execute(const char *command)
    {
        if (command == nullptr)
        {
            return;
        }

        std::string command_str = command;
        mstr::trim(command_str);

        // "reboot" must work even when the executor can't be created (memory
        // pressure) or is busy — handle it directly rather than submitting a
        // command. Never returns.
        if (command_str == "reboot")
        {
            do_reboot();
        }

#ifdef SD_CARD
        // "updatedb stop" must work while a scan occupies the executor — see
        // the matching interception in repl_task().
        if (command_str == "updatedb stop")
        {
            if (updatedb_request_stop())
                ::printf("updatedb: stopping...\r\n");
            else
                ::printf("updatedb: no scan in progress\r\n");
            return;
        }
#endif

#ifdef ENABLE_CONSOLE_TCP
        // "exit" must work even when the executor can't be created
        // (memory pressure) — drop the client without running a command.
        if (command_str == "exit")
        {
            tcp_server.disconnect();
            return;
        }
#endif

#ifdef ENABLE_MODEM
        {
            std::string lowered = command_str;
            mstr::toLower(lowered);
            if (lowered == "at")
            {
                modem_shell_pump(ORIGIN_REMOTE);
                return;
            }
        }
#endif

        if (!command_str.empty())
        {
#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE
            lprint(aiHideKey(command_str));
#else
            lprint(command_str);
#endif
            lprint("\n");

            std::string interpolated_line = interpolateLine(command_str.c_str());

#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE
            // esp_console_run() would cut the line: never save part of a key.
            if (interpolated_line.size() >= max_cmdline_len_ && aiIsKeyLine(interpolated_line))
            {
                lprint("Line too long, not run.\n");
                interpolated_line.clear(); // an empty command does nothing
            }
#endif

            // Acquire/release around the command so WS-submitted commands
            // (no console session holding the executor) still get the 16 KB
            // executor stack. For TCP sessions this just bumps the refcount
            // the session already holds.
            execAcquire();
            int ret;
            esp_err_t err = runCommand(interpolated_line.c_str(), &ret, ORIGIN_REMOTE);
            execRelease();

            resetAfterCommands();

            if (err == ESP_ERR_NOT_FOUND)
                printf("Unrecognized command\n");
            else if (err == ESP_OK && ret != ESP_OK)
                printf("Command returned non-zero error code: 0x%x (%s)\n", ret, esp_err_to_name(ret));
            else if (err != ESP_OK && err != ESP_ERR_INVALID_ARG)
                printf("Internal error: %s\n", esp_err_to_name(err));
        }

#ifdef ENABLE_CONSOLE_TCP
        // Prompt goes to TCP only — the REPL loop owns the UART prompt.
        tcp_server.send(buildPrompt());
#endif
    }

    size_t Console::write(uint8_t c)
    {
        if (_quiet) return 0;
        return fwrite(&c, 1, 1, stdout);
    }

    size_t Console::write(const uint8_t *buffer, size_t size)
    {
        if (_quiet) return 0;
        return fwrite(buffer, 1, size, stdout);
    }

    size_t Console::write(const char *str)
    {
        if (_quiet) return 0;
        return fwrite(str, 1, strlen(str), stdout);
    }

    size_t Console::lprint(const char *str)
    {
        if (!_initialized)
            return -1;
        if (_quiet) return 0;

        size_t z = strlen(str);
        fwrite(str, 1, z, stdout);
#ifdef ENABLE_CONSOLE_TCP
        // stdio is per-task: only the task that installed (or adopted) the
        // tee reaches TCP via stdout. From any other task — e.g. the
        // esp_ping callbacks — mirror to TCP explicitly.
        if (stdout != _tee)
            tcp_server.send(std::string(str, z));
#endif
        return z;
    }
    
    size_t Console::lprint(const std::string &str)
    {
        if (!_initialized)
            return -1;
    
        return lprint(str.c_str());
    }

    size_t Console::printf(const char *fmt...)
    {
        if (!_initialized)
            return -1;
        if (_quiet) return 0;

        va_list vargs;
        va_start(vargs, fmt);
#ifdef ENABLE_CONSOLE_TCP
        // stdio is per-task: only the task that installed (or adopted) the
        // tee reaches TCP via stdout. From any other task — e.g. the
        // esp_ping callbacks printing replies — mirror to TCP explicitly
        // (tcp_server.send() no-ops when no client is connected).
        if (stdout != _tee) {
            char *buf = nullptr;
            int z = vasprintf(&buf, fmt, vargs);
            va_end(vargs);
            if (z < 0 || !buf)
                return 0;
            fwrite(buf, 1, z, stdout);
            tcp_server.send(std::string(buf, z));
            free(buf);
            return z;
        }
#endif
        int z = vfprintf(stdout, fmt, vargs);
        va_end(vargs);
        return z < 0 ? 0 : z;
    }

    size_t Console::_print_number(unsigned long n, uint8_t base)
    {
        char buf[8 * sizeof(long) + 1]; // Assumes 8-bit chars plus zero byte.
        char *str = &buf[sizeof(buf) - 1];
    
        if (!_initialized)
            return -1;
    
        *str = '\0';
    
        // prevent crash if called with base == 1
        if (base < 2)
            base = 10;
    
        do
        {
            unsigned long m = n;
            n /= base;
            char c = m - base * n;
            *--str = c < 10 ? c + '0' : c + 'A' - 10;
        } while (n);
    
        return write(str);
    }
    
    size_t Console::print(const char *str)
    {
        if (!_initialized)
            return -1;
        if (_quiet) return 0;

        return fwrite(str, 1, strlen(str), stdout);
    }
    
    size_t Console::print(const std::string &str)
    {
        if (!_initialized)
            return -1;
    
        return print(str.c_str());
    }
    
    size_t Console::print(int n, int base)
    {
        if (!_initialized)
            return -1;
    
        return print((long)n, base);
    }
    
    size_t Console::print(unsigned int n, int base)
    {
        if (!_initialized)
            return -1;
    
        return print((unsigned long)n, base);
    }
    
    size_t Console::print(long n, int base)
    {
        if (!_initialized)
            return -1;
    
        if (base == 0)
        {
            return write(n);
        }
        else if (base == 10)
        {
            if (n < 0)
            {
                int t = print('-');
                n = -n;
                return _print_number(n, 10) + t;
            }
            return _print_number(n, 10);
        }
        else
        {
            return _print_number(n, base);
        }
    }
    
    size_t Console::print(unsigned long n, int base)
    {
        if (!_initialized)
            return -1;
    
        if (base == 0)
        {
            return write(n);
        }
        else
        {
            return _print_number(n, base);
        }
    }

    size_t Console::println(const char *str)
    {
        if (!_initialized)
            return -1;
    
        size_t n = print(str);
        n += println();
        return n;
    }
    
    size_t Console::println(std::string str)
    {
        if (!_initialized)
            return -1;
    
        size_t n = print(str);
        n += println();
        return n;
    }
    
    size_t Console::println(int num, int base)
    {
        if (!_initialized)
            return -1;
    
        size_t n = print(num, base);
        n += println();
        return n;
    }
};