#ifndef SMB_RMDIR_FAKE_H
#define SMB_RMDIR_FAKE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// smb2_rmdir_async() on a connection whose requests are kept instead of sent
void smb_rmdir_start(void);

// The request waiting for an answer
int smb_rmdir_command(void);    // -1 if there is none
uint32_t smb_rmdir_create_options(void);
int smb_rmdir_deletes(void);    // whether it marks the opened folder for deletion
void smb_rmdir_answer(uint32_t status);

int smb_rmdir_calls(void);      // how often the caller was told a result
int smb_rmdir_result(void);

#ifdef __cplusplus
}
#endif

#endif
