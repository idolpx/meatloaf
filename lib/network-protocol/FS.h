/**
 * Base interface for Protocol adapters that deal with filesystems
 */

#ifndef NETWORKPROTOCOL_FS
#define NETWORKPROTOCOL_FS

#include "Protocol.h"

typedef enum class DIR_FORMAT : uint8_t {
    LONG    = 0x80, // any value with this bit
    A2COL80 = 0x81,
} dirFormat_t;

class NetworkProtocolFS : public NetworkProtocol
{
public:
    /**
     * Is rename implemented?
     */
    bool rename_implemented = false;

    /**
     * Is delete implemented?
     */
    bool delete_implemented = false;

    /**
     * Is mkdir implemented?
     */
    bool mkdir_implemented = false;

    /**
     * Is rmdir implemented?
     */
    bool rmdir_implemented = false;

    /**
     * @brief ctor
     * @param rx_buf pointer to receive buffer
     * @param tx_buf pointer to transmit buffer
     * @param sp_buf pointer to special buffer
     * @return a NetworkProtocolFS object
     */
    NetworkProtocolFS(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf);

    /**
     * dTOR
     */
    virtual ~NetworkProtocolFS();

    /**
     * @brief Open a URL
     * @param url pointer to PeoplesUrlParser pointing to file to open.
     * @param access The access mode (aux1).
     * @param translation The translation mode and directory format (aux2).
     * @return error flag FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t open(PeoplesUrlParser *url, fileAccessMode_t access, netProtoTranslation_t translation);

    /**
     * @brief Close the open URL
     * @return error flag FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t close();

    /**
     * @brief Read len bytes from the open URL.
     * @param len Length in bytes.
     * @return error flag FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t read(unsigned short len);

    /**
     * @brief Write len bytes to the open URL.
     * @param len Length in bytes.
     * @return error flag FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t write(unsigned short len);

    /**
     * @brief Return protocol status information in provided NetworkStatus object.
     * @param status a pointer to a NetworkStatus object to receive status information
     * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    virtual fujiError_t status(NetworkStatus *status);

    /**
     * @brief Return a DSTATS byte for a requested COMMAND byte.
     * @param cmd The Command (0x00-0xFF) for which DSTATS is requested.
     * @return a 0x00 = No payload, 0x40 = Payload to Atari, 0x80 = Payload to FujiNet, 0xFF = Command not supported.
     */
    virtual uint8_t special_inquiry(uint8_t cmd);

    /**
     * @brief execute a command that returns no payload
     * @param cmdFrame a pointer to the passed in command frame for aux1/aux2/etc
     * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t special_00(cmdFrame_t *cmdFrame);

    /**
     * @brief execute a command that returns a payload to the atari.
     * @param sp_buf a pointer to the special buffer
     * @param len Length of data to request from protocol. Should not be larger than buffer.
     * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t special_40(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame);

    /**
     * @brief execute a command that sends a payload to fujinet (most common, XIO)
     * @param sp_buf, a pointer to the special buffer, usually a EOL terminated devicespec.
     * @param len length of the special buffer, typically SPECIAL_BUFFER_SIZE
     */
    virtual fujiError_t special_80(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame);

    /**
     * @brief perform an idempotent command with DSTATS 0x80, that does not require open channel.
     * @param url The URL object.
     * @param cmdFrame command frame.
     */
    virtual fujiError_t perform_idempotent_80(PeoplesUrlParser *url, cmdFrame_t *cmdFrame);

    /**
     * @brief change the values passed to open, after the open
     * @param access The access mode (aux1).
     * @param translation The translation mode and directory format (aux2).
     */
    virtual void set_open_params(fileAccessMode_t access, netProtoTranslation_t translation);

protected:
    /**
     * Stream type typedef
     */
    typedef enum _streamType
    {
        FILE,
        DIR
    } streamType_t;

    /**
     * Is a file or a directory open?
     */
    streamType_t streamType = streamType_t::FILE;

    /**
     * Access mode of the open file or directory
     */
    fileAccessMode_t streamMode = ACCESS_MODE::INVALID;

    /**
     * Format of directory entries, and the translation mode
     */
    dirFormat_t dirFormat = (dirFormat_t)0;

    /**
     * Path of the open file or directory
     */
    std::string opened_path;

    /**
     * Directory of currently open file
     */
    std::string dir;

    /**
     * Filename of currently open file
     */
    std::string filename;

    /**
     * Filename for destination (e.g. rename)
     */
    std::string destFilename;

    /**
     * File size
     */
    int fileSize = 0;

    /**
     * Directory buffer
     */
    std::string dirBuffer;

    /**
     * Were all the entries put in dirBuffer?
     */
    bool dirComplete = true;
    
    /**
     * Is open file a directory?
     */
    bool is_directory = false;

    /**
     * The mode of the open file
     */
    uint16_t mode = 0;

    /**
     * Is open file locked?
     */
    bool is_locked = false;

    /**
     * @brief Open a file via path.
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t open_file();

    /**
     * @brief open a file handle to fd
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t open_file_handle() = 0;

    /**
     * @brief Open a Directory via path
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t open_dir();

    /**
     * @brief Open directory handle
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t open_dir_handle() = 0;

    /**
     * @brief Do mount
     * @param url the url to mount
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t mount(PeoplesUrlParser *url) = 0;

    /**
     * @brief Unmount TNFS server specified in mountInfo.
     * @return  FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t umount() = 0;

    /**
     * @brief Translate filesystem error codes to Atari error codes. Sets error in Protocol.
     */
    virtual void fserror_to_error() = 0;

    /**
     * @brief Resolve filename at url. Gets directory, searches for file,
     *        if path not found, the file is passed through util_crunch,
     *        and a second attempt is done.
     */
    virtual void resolve();

    /**
     * Update dir and filename
     * @param path the path to update dir and filename with.
     */
    void update_dir_filename(const std::string &path);

    /**
     * Get the path of a file or directory from its URL
     * @param url the URL to get the path from
     * @return the path
     */
    virtual std::string file_path(PeoplesUrlParser *url) { return url->path; }

    /**
     * @brief Read from file
     * @param len the number of bytes requested
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error
     */
    virtual fujiError_t read_file(unsigned short len);

    /**
     * @brief Read from file handle
     * @param buf destination buffer
     * @param len the number of bytes requested
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error
     */
    virtual fujiError_t read_file_handle(uint8_t *buf, unsigned short len) = 0;

    /**
     * @brief Read from directory
     * @param len the number of bytes requested
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error
     */
    virtual fujiError_t read_dir(unsigned short len);

    /**
     * @brief add entries to dirBuffer
     * @param want stop when it holds this many bytes
     */
    void fill_dir_buffer(size_t want);

    /**
     * @brief Can read_dir_entry() wait for data, so that it is better to read
     * the entries while they are sent? If not, all are read by open_dir().
     */
    virtual bool is_dir_streamed() { return false; }

    /**
     * @brief read next directory entry.
     * @param buf the target buffer
     * @param len length of target buffer
     */
    virtual fujiError_t read_dir_entry(char *buf, unsigned short len) = 0;

    /**
     * @brief return status from file (e.g. # of bytes remaining.)
     * @param Pointer to NetworkStatus object to inject new data.
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t status_file(NetworkStatus *status);

    /**
     * @brief return status from directory (e.g. # of bytes remaining.)
     * @param Pointer to NetworkStatus object to inject new data.
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t status_dir(NetworkStatus *status);

    /**
     * @brief close file.
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t close_file();

    /**
     * @brief close file handle
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error
     */
    virtual fujiError_t close_file_handle() = 0;

    /**
     * @brief close directory.
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t close_dir();

    /**
     * @brief Close directory handle
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t close_dir_handle() = 0;

    /**
     * @brief Write to file
     * @param len the number of bytes requested
     * @return FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    virtual fujiError_t write_file(unsigned short len);

    /**
     * @brief for len requested, break up into number of required
     *        tnfs_write() blocks.
     * @param len Requested # of bytes.
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t write_file_handle(uint8_t *buf, unsigned short len) = 0;

    /**
     * @brief get status of file, filling in filesize. mount() must have already been called.
     */
    virtual fujiError_t stat() = 0;

    /**
     * @brief Rename file specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file/dest to rename
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t rename(PeoplesUrlParser *url);

    /**
     * @brief Delete file specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t del(PeoplesUrlParser *url);

    /**
     * @brief Make directory specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t mkdir(PeoplesUrlParser *url);

    /**
     * @brief Remove directory specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t rmdir(PeoplesUrlParser *url);

    /**
     * @brief lock file specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t lock(PeoplesUrlParser *url);

    /**
     * @brief unlock file specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t unlock(PeoplesUrlParser *url);

};

#endif /* NETWORKPROTOCOL_FS */
