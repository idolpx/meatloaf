// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// cast:// command/status channel: PETSCII commands in, one status line per refill out
#pragma once
#include "cast_command.h"
#include "cast_driver.h"
#include "meatloaf.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

class CASTMStream : public MStream
{
public:
    CASTMStream(std::string url, std::shared_ptr<CastDriver> driver, std::string meatloaf_ip,
                std::vector<std::string> web_roots,
                std::function<bool(const std::string &)> local_file_ok);

    bool open(std::ios_base::openmode mode) override;
    void close() override;
    bool isOpen() override { return open_; }
    uint32_t read(uint8_t *buf, uint32_t size) override;
    uint32_t write(const uint8_t *buf, uint32_t size) override;
    bool seek(uint32_t) override { return false; }
    uint32_t size() override { return 0; }
    uint32_t available() override;
    uint32_t position() override { return pos_; }
    bool eos() override { return false; }
    bool isNetwork() override { return true; }
    // Runs one command line as if written; false if it failed (its error is the next status).
    bool run(const std::string &line) { execute(line); return !has_error_; }

private:
    void execute(const std::string &line);
    void buildLine();

    std::shared_ptr<CastDriver> driver_;
    std::string ip_;
    std::vector<std::string> roots_;
    std::function<bool(const std::string &)> local_ok_;
    CastLineBuffer lb_;
    bool open_ = false;
    bool has_error_ = false;
    std::string error_;
    bool line_active_ = false;
    std::string line_;
    size_t line_pos_ = 0;
    uint32_t pos_ = 0;
};
