// libsmb2's smb2_rmdir_async(), with the requests it makes kept instead of sent.
#include "smb_rmdir_fake.h"

#define HAVE_STDINT_H
#define HAVE_STDLIB_H
#define HAVE_STRING_H
#define HAVE_TIME_H
#define HAVE_UNISTD_H
#define HAVE_SYS_TYPES_H
#ifndef _U_
#define _U_
#endif
#include "../../../components/libsmb2/lib/libsmb2.c"
#include "../../../components/libsmb2/lib/errors.c"

static const smb2_file_id opened = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

static struct smb2_context connection;
static struct smb2_pdu request;
static int command;
static uint32_t create_options;
static int deletes;
static smb2_command_cb waiting;
static void *waiting_data;
static int calls;
static int result;

static struct smb2_pdu *keep(int which, smb2_command_cb cb, void *cb_data)
{
    command = which;
    waiting = cb;
    waiting_data = cb_data;
    return &request;
}

struct smb2_pdu *smb2_cmd_create_async(struct smb2_context *smb2, struct smb2_create_request *req,
                                       smb2_command_cb cb, void *cb_data)
{
    create_options = req->create_options;
    return keep(SMB2_CREATE, cb, cb_data);
}

struct smb2_pdu *smb2_cmd_set_info_async(struct smb2_context *smb2, struct smb2_set_info_request *req,
                                         smb2_command_cb cb, void *cb_data)
{
    const struct smb2_file_disposition_info *info = req->input_data;
    deletes = req->info_type == SMB2_0_INFO_FILE &&
              req->file_info_class == SMB2_FILE_DISPOSITION_INFORMATION &&
              memcmp(req->file_id, opened, sizeof(opened)) == 0 && info->delete_pending == 1;
    return keep(SMB2_SET_INFO, cb, cb_data);
}

struct smb2_pdu *smb2_cmd_close_async(struct smb2_context *smb2, struct smb2_close_request *req,
                                      smb2_command_cb cb, void *cb_data)
{
    return keep(SMB2_CLOSE, cb, cb_data);
}

void smb2_queue_pdu(struct smb2_context *smb2, struct smb2_pdu *pdu) {}
void smb2_set_error(struct smb2_context *smb2, const char *format, ...) {}
void smb2_set_nterror(struct smb2_context *smb2, int nterror, const char *format, ...) {}

static void done(struct smb2_context *smb2, int status, void *command_data, void *private_data)
{
    calls++;
    result = status;
}

void smb_rmdir_start(void)
{
    command = -1;
    create_options = 0;
    deletes = 0;
    calls = 0;
    result = 0;
    smb2_rmdir_async(&connection, "folder", done, NULL);
}

void smb_rmdir_answer(uint32_t status)
{
    struct smb2_create_reply reply = {0};
    memcpy(reply.file_id, opened, sizeof(opened));
    command = -1;
    waiting(&connection, status, &reply, waiting_data);
}

int smb_rmdir_command(void) { return command; }
uint32_t smb_rmdir_create_options(void) { return create_options; }
int smb_rmdir_deletes(void) { return deletes; }
int smb_rmdir_calls(void) { return calls; }
int smb_rmdir_result(void) { return result; }
