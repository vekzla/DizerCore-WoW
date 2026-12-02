/*
 * FCBots database connection (fcbots schema, sql/base/fcbots_database.sql).
 * Prepared statements are added as the FCBots tables are used (Phase 4).
 */

#ifndef _FCBOTSDATABASE_H
#define _FCBOTSDATABASE_H

#include "MySQLConnection.h"

enum FCBotsDatabaseStatements : uint32
{
    /*  Naming standard for defines:
        {DB}_{SEL/INS/UPD/DEL/REP}_{Summary of data changed}
    */

    FCBOTS_INS_BOT_ACCOUNT,

    MAX_FCBOTSDATABASE_STATEMENTS
};

class TC_DATABASE_API FCBotsDatabaseConnection : public MySQLConnection
{
public:
    typedef FCBotsDatabaseStatements Statements;

    FCBotsDatabaseConnection(MySQLConnectionInfo& connInfo, ConnectionFlags connectionFlags);
    ~FCBotsDatabaseConnection();

    //- Loads database type specific prepared statements
    void DoPrepareStatements() override;
};

#endif
