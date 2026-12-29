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

// QR: - QR Code Generator
// 
// qr:{version}/{ecc}/{output}/{data}
//
// version: 0-40    0 = Automatically select minimum version to fit data
// ecc:     0-3     ECC_LOW, ECC_MEDIUM, ECC_QUARTILE, ECC_HIGH
//                  With version 0 this is the lowest level allowed: the best one
//                  that fits the chosen version is used. Default ECC_LOW for
//                  version 0 (smallest code), ECC_HIGH for a fixed version.
// output:  0       BINARY, ANSI, BITMAP, SVG, ATASCII, PETSCII
// data             Null terminated data to be encoded, may contain slashes
//

#ifndef MEATLOAF_SCHEME_QRCODE
#define MEATLOAF_SCHEME_QRCODE

#include <string>
#include <vector>
#include "qrmanager.h"
#include "meatloaf.h"
#include "utils.h"


/********************************************************
 * MStream I
 ********************************************************/

class QRMStream: public MStream 
{
    std::vector<uint8_t> qrcode;

    uint32_t generate(std::string data)
    {
        uint8_t version = 0; // default version
        uint8_t ecc = ECC_LOW;      // default ecc for an automatic version

        //Debug_printv("data[%s]", data.c_str());
        // Only leading numbers are options. The rest is the data, which can
        // hold slashes of its own ("0/3/https://host/a").
        auto option = [&data](uint8_t &value) {
            auto slash = data.find('/');
            if (slash == std::string::npos)
                return false;
            std::string token = data.substr(0, slash);
            if (!mstr::isNumeric(token))
                return false;
            value = atoi(token.c_str());
            data.erase(0, slash + 1);
            return true;
        };
        if (option(version) && !option(ecc) && version)
            ecc = ECC_HIGH; // default ecc for a fixed version

        //Debug_printv("qrcode version[%d] ecc[%d] data[%s]", version, (qr_ecc_t)ecc, data.c_str());
        // uint16_t len = data.size();
        // void *b45data = malloc(len * 3);
        // void *b45data_len = malloc(sizeof(uint16_t));
        // qrcode_encodeBase45((unsigned char*)b45data, (uint16_t*)&b45data_len, (unsigned char*)data.c_str(), len);
        // data = (char*)b45data;
        // free(b45data);

        qrcode.clear();
        qrcode.shrink_to_fit();
        QRManager qrManager = QRManager(version, (qr_ecc_t)ecc, QR_OUTPUT_MODE_PETSCII);

        //qrcode = qrManager.encode(data.c_str());

        qrManager.data = data;
        qrcode = qrManager.encode();

        //auto qr = util_hexdump(qrcode.data(), qrcode.size());
        //Debug_printf("qrcode [%d]\r\n%s\r\n", qrcode.size(), qr.c_str());

        return qrcode.size();
    }

public:
    QRMStream(std::string &path, std::ios_base::openmode m): MStream(path) {
        //url = path;
        path = mstr::drop(path, 4); // drop "QR:/"
        _size = generate(path);
        Debug_printv("Generated QR code of size[%d]", _size);
    }

     // MStream methods
    bool isOpen() override { return true; };

    bool open(std::ios_base::openmode mode) override { return true; };
    void close() override {};

    uint32_t read(uint8_t* buf, uint32_t size) override
    {
        Debug_printv("position[%d] size[%d]", _position, size);
        if (size > (_size - _position)) {
            size = _size - _position;
        }
        if (size < 1)
            return 0;

        memcpy(buf, (qrcode.data() + _position), size);
        _position += size;
        Debug_printv("position[%d] size[%d]", _position, size);

        return size;
    };
     uint32_t write(const uint8_t *buf, uint32_t size) override
    {
        char *s = reinterpret_cast<char*>(const_cast<uint8_t*>(buf));
        _position = 0;
        Debug_printv("position[%d] size[%d] buf[%s]", _position, size, s);
        // Regenerate the QR from the written data and update _size so the new
        // code can be read back from this same stream. Return bytes consumed.
        _size = generate(std::string(s, size));
        return size;
    };

    bool seek(uint32_t pos) override { return position(pos); };
};


/********************************************************
 * MFile
 ********************************************************/

class QRMFile: public MFile
{
public:

    QRMFile(std::string path): MFile(path)
    {
        Debug_printv("path[%s]", path.c_str());
        type = MFILE_OTHER;
    };

    bool isDirectory() override { return false; };

    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode=std::ios_base::in) override 
    {
        std::shared_ptr<MStream> istream = std::make_shared<QRMStream>(url, mode);
        size = istream->size();
        return istream;
    };
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> is) override { return is; };
};


/********************************************************
 * MFileSystem
 ********************************************************/

class QRMFileSystem: public MFileSystem
{
public:
    QRMFileSystem(): MFileSystem("qrcode") {};

    bool handles(std::string name) {
        return mstr::startsWith(name, (char *)"qr:", false);
    }

    MFile* getFile(std::string path) override {
        return new QRMFile(path);
    }
};

#endif // MEATLOAF_SCHEME_QRCODE