#ifndef COMMAND_CATALOG_H
#define COMMAND_CATALOG_H

typedef struct {
    char **names;
    int count;
    int capacity;
    int live;
} CommandCatalog;

void free_catalog(CommandCatalog *catalog);
void load_catalog(CommandCatalog *catalog, const char *commands_file, unsigned short port);

#endif
