/*
 * ipc.h - application messages in the shared memory window
 *
 * The application's protocol, between Linux and this core (and later between
 * the two cores), is a sequence of ipc_message: a type, a size and a
 * variable-length payload. Linux writes one at the start of the window's
 * application area and sends an IPI_MSG_DOORBELL (ipi.h); the event loop
 * calls the handler registered for its type, which writes the reply over the
 * same message, and rings back.
 *
 * Plain C, so Linux userspace and other firmware can include it as is.
 */

#ifndef IPC_H
#define IPC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ipc_message {
    uint32_t message_type;      /* what it is: picks the handler */
    uint32_t message_size;      /* bytes in message_data[], header excluded */
    uint32_t message_data[];    /* payload, message_size bytes */
};

#define IPC_HEADER_SIZE     8U  /* sizeof(struct ipc_message) */

/*
 * Answered by the event loop itself, with no handler: the reply's
 * message_data is the firmware's version as ASCII text, message_size bytes,
 * not NUL-terminated. The text is the one main() gave set_version(), or the
 * git commit the firmware was built from (git describe --always --dirty),
 * followed by " (TCM)" or " (DDR)": where the image runs.
 * The firmware also writes "version: <text>" to its log. The request's size
 * and data are ignored. No handler may be registered for it.
 */
#define IPC_MSG_VERSION     0U

/*
 * Reply type for a message the firmware could not serve. message_size is 8,
 * message_data[0] is an IPC_ERR_* code and message_data[1] the type of the
 * message that was refused. No handler may be registered for it.
 */
#define IPC_MSG_ERROR       0xFFFFFFFFU

#define IPC_ERR_UNKNOWN_TYPE    1U  /* no handler for that type */
#define IPC_ERR_BAD_SIZE        2U  /* message_size larger than the window allows */

#ifdef __cplusplus
}
#endif

#endif /* IPC_H */
