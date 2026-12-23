/* What leanos's ssh has of Dropbear (third_party/dropbear), where it differs from the default:
   the client, one connection, no listening. */
#define DROPBEAR_CLI_LOCALTCPFWD 0
#define DROPBEAR_CLI_REMOTETCPFWD 0
#define DROPBEAR_CLI_AGENTFWD 0         /* no Unix sockets */
#define DROPBEAR_CLI_PROXYCMD 0
#define DROPBEAR_CLI_NETCAT 0
#define DROPBEAR_USE_SSH_CONFIG 1       /* ~/.ssh/config */
#define DROPBEAR_SK_KEYS 0
#define DROPBEAR_ENABLE_GCM_MODE 1
#define DROPBEAR_SHA2_512_HMAC 1
#define DROPBEAR_PATH_SSH_PROGRAM "/bin/ssh"
#define DROPBEAR_SVR_PASSWORD_AUTH 0    /* there is no server */
