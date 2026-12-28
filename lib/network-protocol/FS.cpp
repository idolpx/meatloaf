/**
 * NetworkProtocolFS
 *
 * Implementation
 */

#include "FS.h"

#include <stdlib.h>
#include <string.h>

#include "../../include/debug.h"

#include "status_error_codes.h"
#include "string_utils.h"
#include "utils.h"

#include <cstring>
#include <memory>
#include <iostream>
#include <vector>

#define ENTRY_BUFFER_SIZE 256
#define DIR_STREAM_SIZE 512 // bytes of listing to prepare at a time, about 12 entries

NetworkProtocolFS::NetworkProtocolFS(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf)
    : NetworkProtocol(rx_buf, tx_buf, sp_buf)
{
    fileSize = 0;
}

NetworkProtocolFS::~NetworkProtocolFS()
{
}

fujiError_t NetworkProtocolFS::open(PeoplesUrlParser *url, fileAccessMode_t access, netProtoTranslation_t translation)
{
    // Call base class.
    NetworkProtocol::open(url, access, translation);
    fileSize = 0;
    streamMode = access;
    dirFormat = (dirFormat_t)translation;

    update_dir_filename(file_path(url));

    if (mount(url) != FUJI_ERROR::NONE)
        return FUJI_ERROR::UNSPECIFIED;

    // mount() may have changed the path.
    opened_path = file_path(url);

    fujiError_t err;

    if (access == ACCESS_MODE::DIRECTORY || access == ACCESS_MODE::DIRECTORY_ALT)
    {
        err = open_dir();
    }
    else
    {
        err = open_file();
    }

    if (err != FUJI_ERROR::NONE)
    {
        // Nothing will close this, so disconnect now, and keep the reason.
        auto open_error = error;
        umount();
        error = open_error;
    }

    return err;
}

void NetworkProtocolFS::set_open_params(fileAccessMode_t access, netProtoTranslation_t translation)
{
    NetworkProtocol::set_open_params(access, translation);
    streamMode = access;
    dirFormat = (dirFormat_t)translation;
}

fujiError_t NetworkProtocolFS::open_file()
{
    update_dir_filename(opened_path);

    if (streamMode == ACCESS_MODE::READ || streamMode == ACCESS_MODE::WRITE)
        resolve();
    else
        stat();

    update_dir_filename(opened_path);

    streamType = streamType_t::FILE;

    if (opened_path.empty())
        return FUJI_ERROR::UNSPECIFIED;

    return open_file_handle();
}

fujiError_t NetworkProtocolFS::open_dir()
{
    streamType = streamType_t::DIR;
#ifndef BUILD_ATARI
    this->setLineEnding("\r\n");
#endif /* BUILD_RS232 */
    dirBuffer.clear();
    dirBuffer.shrink_to_fit();
    update_dir_filename(opened_path);

    // assume everything if no filename.
    if (filename.empty())
        filename = "*";

#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolFS::open_dir(%s)\r\n", opened_url->url.c_str());
#endif

    if (opened_path.empty())
    {
        return FUJI_ERROR::UNSPECIFIED;
    }

    if (open_dir_handle() != FUJI_ERROR::NONE)
    {
        fserror_to_error();
        return FUJI_ERROR::UNSPECIFIED;
    }

    dirComplete = false;
    fill_dir_buffer(is_dir_streamed() ? DIR_STREAM_SIZE : SIZE_MAX);

    return error == NDEV_STATUS::SUCCESS ? FUJI_ERROR::NONE : FUJI_ERROR::UNSPECIFIED;
}

void NetworkProtocolFS::fill_dir_buffer(size_t want)
{
    std::vector<uint8_t> entryBuffer(ENTRY_BUFFER_SIZE);

    while (dirBuffer.length() < want)
    {
        if (read_dir_entry((char *)entryBuffer.data(), ENTRY_BUFFER_SIZE - 1) != FUJI_ERROR::NONE)
        {
            dirComplete = true;
            break;
        }

        if (entryBuffer.at(0) == '.' || entryBuffer.at(0) == '/')
            continue;

        if ((uint8_t)dirFormat & (uint8_t)DIR_FORMAT::LONG)
        {
            // Long entry
            if (dirFormat == DIR_FORMAT::A2COL80) // Apple2 80 col format.
                dirBuffer += util_long_entry_apple2_80col((char *)entryBuffer.data(), fileSize, is_directory) + lineEnding;
            else
                dirBuffer += util_long_entry((char *)entryBuffer.data(), fileSize, is_directory) + lineEnding;
        }
        else
        {
            // 8.3 entry
            dirBuffer += util_entry(util_crunch((char *)entryBuffer.data()), fileSize, is_directory, is_locked) + lineEnding;
        }
        fserror_to_error();

        // Clearing the buffer for reuse
        std::fill(entryBuffer.begin(), entryBuffer.end(), 0); // fenrock was right.
    }

    if (!dirComplete)
        return;

#ifdef BUILD_ATARI
    // Finally, drop a FREE SECTORS trailer.
    dirBuffer += "999+FREE SECTORS\x9b";
#endif /* BUILD_ATARI */

    if (error == NDEV_STATUS::END_OF_FILE)
        error = NDEV_STATUS::SUCCESS;
}

void NetworkProtocolFS::update_dir_filename(const std::string &path)
{
    size_t found = path.find_last_of("/");

    dir = util_get_canonical_path(path.substr(0, found + 1));
    filename = path.substr(found + 1);

    // transform the possible everything wildcards
    if (filename == "*.*" || filename == "-" || filename == "**" || filename == "*")
        filename = "*";
}

fujiError_t NetworkProtocolFS::close()
{
    fujiError_t err;
    // call base class.
    NetworkProtocol::close();

    switch (streamType)
    {
    case FILE:
        err = close_file();
        break;
    case DIR:
        err = close_dir();
        break;
    default:
        err = FUJI_ERROR::NONE;
    }

    if (err == FUJI_ERROR::NONE)
        fserror_to_error();

    if (umount() != FUJI_ERROR::NONE)
        return FUJI_ERROR::UNSPECIFIED;

    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolFS::close_file()
{
    return close_file_handle();
}

fujiError_t NetworkProtocolFS::close_dir()
{
    return close_dir_handle();
}

fujiError_t NetworkProtocolFS::read(unsigned short len)
{
    fujiError_t ret;

    is_write = false;

    switch (streamType)
    {
    case FILE:
        ret =  read_file(len);
        break;
    case DIR:
        ret = read_dir(len);
        break;
    default:
        ret = FUJI_ERROR::UNSPECIFIED;
    }

    return ret;
}

fujiError_t NetworkProtocolFS::read_file(unsigned short len)
{
    std::vector<uint8_t> buf = std::vector<uint8_t>(len);

#ifdef VERBOSE_HTTP
    Debug_printf("NetworkProtocolFS::read_file(%u)\r\n", len);
#endif

    if (receiveBuffer->length() == 0)
    {
        // Do block read.
        if (read_file_handle(buf.data(), len) != FUJI_ERROR::NONE)
        {
#ifdef VERBOSE_PROTOCOL
            Debug_printf("Nothing new from adapter, bailing.\n");
#endif
            return FUJI_ERROR::UNSPECIFIED;
        }

        // Append to receive buffer.
        receiveBuffer->insert(receiveBuffer->end(), buf.begin(), buf.end());
        fileSize -= len;
    }
    else
    {
        // What is left of the last read is translated already
        error = NDEV_STATUS::SUCCESS;
        return FUJI_ERROR::NONE;
    }

    // Pass back to base class for translation.
    return NetworkProtocol::read(len);
}

fujiError_t NetworkProtocolFS::read_dir(unsigned short len)
{
    fujiError_t ret;

    if (receiveBuffer->length() == 0)
    {
        if (dirBuffer.empty() && !dirComplete)
            fill_dir_buffer(DIR_STREAM_SIZE);
        *receiveBuffer = dirBuffer.substr(0, len);
        dirBuffer.erase(0, len);
        dirBuffer.shrink_to_fit();
    }

    ret = NetworkProtocol::read(len);

    return ret;
}

fujiError_t NetworkProtocolFS::write(unsigned short len)
{
    is_write = true;
    len = translate_transmit_buffer();
    return write_file(len); // Do more here? not sure.
}

fujiError_t NetworkProtocolFS::write_file(unsigned short len)
{
    if (write_file_handle((uint8_t *)transmitBuffer->data(), len) != FUJI_ERROR::NONE)
        return FUJI_ERROR::UNSPECIFIED;

    transmitBuffer->erase(0, len);
    error = NDEV_STATUS::SUCCESS;
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolFS::status(NetworkStatus *status)
{
    switch (streamType)
    {
    case FILE:
        return status_file(status);
        break;
    case DIR:
        return status_dir(status);
        break;
    default:
        return FUJI_ERROR::UNSPECIFIED;
    }
}

#ifdef BUILD_ATARI
#define WAITING_CAP 512
#else
#define WAITING_CAP 65534
#endif

fujiError_t NetworkProtocolFS::status_file(NetworkStatus *status)
{
    unsigned int remaining;

    if (streamMode == ACCESS_MODE::WRITE) {
        status->rxBytesWaiting = 0;
        remaining = fileSize;
    }
    else {
        remaining = fileSize + receiveBuffer->length();
        status->rxBytesWaiting = remaining > WAITING_CAP ? WAITING_CAP : remaining;
    }

    status->connected = remaining > 0 ? 1 : 0;
    if (is_write)
        status->error = error;
    else
        status->error = remaining > 0 ? error : NDEV_STATUS::END_OF_FILE;

#if 0
    // This will reset the status->rxBytesWaiting that we just calculated above
    NetworkProtocol::status(status);
#endif

    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolFS::status_dir(NetworkStatus *status)
{
    if (receiveBuffer->length() == 0 && dirBuffer.empty() && !dirComplete)
        fill_dir_buffer(DIR_STREAM_SIZE);

    status->rxBytesWaiting = dirBuffer.length();
    status->connected = dirBuffer.length() > 0 ? 1 : 0;
    status->error = dirBuffer.length() > 0 ? error : NDEV_STATUS::END_OF_FILE;

    NetworkProtocol::status(status);

    return FUJI_ERROR::NONE;
}

uint8_t NetworkProtocolFS::special_inquiry(uint8_t cmd)
{
    uint8_t ret;

    switch (cmd)
    {
    default:
        ret = 0xFF; // Not implemented.
    }

    return ret;
}

fujiError_t NetworkProtocolFS::special_00(cmdFrame_t *cmdFrame)
{
    switch (cmdFrame->comnd)
    {
    default:
        error = NDEV_STATUS::NOT_IMPLEMENTED;
        return FUJI_ERROR::UNSPECIFIED;
    }
}

fujiError_t NetworkProtocolFS::special_40(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame)
{
    switch (cmdFrame->comnd)
    {
    default:
        error = NDEV_STATUS::NOT_IMPLEMENTED;
        return FUJI_ERROR::UNSPECIFIED;
    }
}

fujiError_t NetworkProtocolFS::special_80(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame)
{
    switch (cmdFrame->comnd)
    {
    default:
        error = NDEV_STATUS::NOT_IMPLEMENTED;
        return FUJI_ERROR::UNSPECIFIED;
    }
}

void NetworkProtocolFS::resolve()
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolFS::resolve(%s,%s,%s)\r\n", opened_path.c_str(), dir.c_str(), filename.c_str());
#endif

    if (stat() != FUJI_ERROR::NONE)
    {
        // File wasn't found, let's try resolving against the crunched filename
        std::string crunched_filename = util_crunch(filename);

        char e[256]; // current entry.

        filename = "*"; // Temporarily reset filename to search for all files.

        if (open_dir_handle() != FUJI_ERROR::NONE) // couldn't open dir, return path as is.
        {
            fserror_to_error();
            return;
        }

        while (read_dir_entry(e, 255) == FUJI_ERROR::NONE)
        {
            std::string current_entry = std::string(e);
            std::string crunched_entry = util_crunch(current_entry);

#ifdef VERBOSE_PROTOCOL
            Debug_printf("current entry \"%s\" crunched entry \"%s\"\r\n", current_entry.c_str(), crunched_entry.c_str());
#endif

            if (crunched_filename == crunched_entry)
            {
                opened_path = dir + current_entry;
                stat(); // TODO: see if this assumption of success holds true in all cases?
                break;
            }
        }
        // We failed to resolve. clear, if we're reading, otherwise pass back original path.
        close_dir_handle();
    }

#ifdef VERBOSE_PROTOCOL
    Debug_printf("Resolved to %s\r\n", opened_url->url.c_str());
#endif

    // Clear file size, if resolved to write and not append.
    if (streamMode == ACCESS_MODE::WRITE)
        fileSize = 0;

}

fujiError_t NetworkProtocolFS::perform_idempotent_80(PeoplesUrlParser *url, cmdFrame_t *cmdFrame)
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolFS::perform_idempotent_80, url: %s cmd: 0x%02X\r\n", url->url.c_str(), cmdFrame->comnd);
#endif
    // The path ends at a ? or a #, so the command would act on another file.
    // HTTP may have a ?, since it sends the whole URL.
    if (url->mRawUrl.find_first_of(mstr::startsWith(url->scheme, "http", false) ? "#" : "?#") != std::string::npos)
    {
        error = NDEV_STATUS::INVALID_DEVICESPEC;
        return FUJI_ERROR::UNSPECIFIED;
    }

    switch (cmdFrame->comnd)
    {
    case FUJI_CMD_RENAME:
        return rename(url);
    case FUJI_CMD_DELETE:
        return del(url);
    case FUJI_CMD_LOCK:
        return lock(url);
    case FUJI_CMD_UNLOCK:
        return unlock(url);
    case FUJI_CMD_MKDIR:
        return mkdir(url);
    case FUJI_CMD_RMDIR:
        return rmdir(url);
    default:
#ifdef VERBOSE_PROTOCOL
        Debug_printf("Uncaught idempotent command: 0x%02X\r\n", cmdFrame->comnd);
#endif
        return FUJI_ERROR::UNSPECIFIED;
    }
}

fujiError_t NetworkProtocolFS::rename(PeoplesUrlParser *url)
{
    update_dir_filename(file_path(url));

    // Preprocessing routine to parse out comma position.

    size_t comma_pos = filename.find_first_of(",");

    // No comma found, return invalid devicespec error.
    if (comma_pos == std::string::npos)
    {
        error = NDEV_STATUS::INVALID_DEVICESPEC;
        return FUJI_ERROR::UNSPECIFIED;
    }

    destFilename = dir + filename.substr(comma_pos + 1);
    filename = dir + filename.substr(0, comma_pos);

#ifdef VERBOSE_PROTOCOL
    Debug_printf("RENAME destfilename, %s, filename, %s\r\n", destFilename.c_str(), filename.c_str());
#endif

    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolFS::del(PeoplesUrlParser *url)
{
    error = NDEV_STATUS::NOT_IMPLEMENTED;
    return FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolFS::mkdir(PeoplesUrlParser *url)
{
    error = NDEV_STATUS::NOT_IMPLEMENTED;
    return FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolFS::rmdir(PeoplesUrlParser *url)
{
    error = NDEV_STATUS::NOT_IMPLEMENTED;
    return FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolFS::lock(PeoplesUrlParser *url)
{
    error = NDEV_STATUS::NOT_IMPLEMENTED;
    return FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolFS::unlock(PeoplesUrlParser *url)
{
    error = NDEV_STATUS::NOT_IMPLEMENTED;
    return FUJI_ERROR::UNSPECIFIED;
}
