#ifndef CLI_H
#define CLI_H

/* Create the CLI task and hook up USB serial input. Call after stdio_init_all() and
 * before the scheduler starts. */
void CLI_init(void);

#endif /*CLI_H*/
