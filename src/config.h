/* config.h - API settings loaded from the environment and a tiny .env file. */
#ifndef SA_CONFIG_H
#define SA_CONFIG_H

#define SA_API_KEY_MAX 1024
#define SA_URL_MAX 1024
#define SA_MODEL_MAX 256

typedef struct {
    char api_key[SA_API_KEY_MAX];
    char base_url[SA_URL_MAX];
    char model[SA_MODEL_MAX];
    char lang[8];
} Config;

void config_defaults(Config *c);
/* Reads `dotenv` (KEY=VALUE, no export/multiline). Real environment variables
 * win over the file. */
void config_load(Config *c, const char *dotenv);
/* Writes the four known keys back; never stores anything else. */
int config_save(const Config *c, const char *dotenv, char **err);

#endif
