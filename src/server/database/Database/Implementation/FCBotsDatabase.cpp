/*
 * FCBots database connection. See FCBotsDatabase.h.
 */

#include "FCBotsDatabase.h"
#include "MySQLPreparedStatement.h"

void FCBotsDatabaseConnection::DoPrepareStatements()
{
    if (!m_reconnecting)
        m_stmts.resize(MAX_FCBOTSDATABASE_STATEMENTS);
    PrepareStatement(FCBOTS_INS_BOT_ACCOUNT,
        "INSERT INTO bot_accounts (account_id, account_type) VALUES (?, 1) "
        "ON DUPLICATE KEY UPDATE account_type = 1", CONNECTION_ASYNC);
}

FCBotsDatabaseConnection::FCBotsDatabaseConnection(MySQLConnectionInfo& connInfo, ConnectionFlags connectionFlags)
    : MySQLConnection(connInfo, connectionFlags)
{
}

FCBotsDatabaseConnection::~FCBotsDatabaseConnection()
{
}
