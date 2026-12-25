/******************************************************************************\
 * Copyright (c) 2026
 *
 * Author(s):
 *  Peter L Jones
 *
 * Licensed under AGPL 3.0 or any later version. See COPYING for details.
 *
\******************************************************************************/

#include <QtTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextFragment>
#include "chatdlg.h"

class CTestChatDlg : public QObject
{
    Q_OBJECT

private slots:
    void Links_data();
    void Links();
};

void CTestChatDlg::Links_data()
{
    QTest::addColumn<QString> ( "strInput" );
    QTest::addColumn<QStringList> ( "strLinks" );
    QTest::addColumn<QStringList> ( "strLabels" );

    QTest::newRow ( "closing paragraph tag" ) << QString ( "<p>Rules at https://example.com/rules</p>" ) << QStringList{ "https://example.com/rules" }
                                              << QStringList{ "https://example.com/rules" };
    QTest::newRow ( "line break tag" ) << QString ( "Rules and schedule: https://example.com<br>Have fun!" ) << QStringList{ "https://example.com" }
                                       << QStringList{ "https://example.com" };
    QTest::newRow ( "opening tag" ) << QString ( "https://example.com<b>bold</b>" ) << QStringList{ "https://example.com" }
                                    << QStringList{ "https://example.com" };
    QTest::newRow ( "greater than" ) << QString ( "<p>https://example.com>tail</p>" ) << QStringList{ "https://example.com" }
                                     << QStringList{ "https://example.com" };
    QTest::newRow ( "quote" ) << QString ( "https://example.com\"tail" ) << QStringList{ "https://example.com" }
                              << QStringList{ "https://example.com" };
    QTest::newRow ( "punctuation" ) << QString ( "http://example.com/a?b=c, https://example.org/rules! https://example.net/?." )
                                    << QStringList{ "http://example.com/a?b=c", "https://example.org/rules", "https://example.net/" }
                                    << QStringList{ "http://example.com/a?b=c", "https://example.org/rules", "https://example.net/" };
    QTest::newRow ( "whitespace" ) << QString ( "https://example.com\nhttps://example.org" )
                                   << QStringList{ "https://example.com", "https://example.org" }
                                   << QStringList{ "https://example.com", "https://example.org" };
    QTest::newRow ( "explicit anchor" ) << QString ( "<a href=\"https://example.com\">rules</a> https://example.org" )
                                        << QStringList{ "https://example.com" } << QStringList{ "rules" };
    QTest::newRow ( "escaped player text" ) << QString ( "Use &lt;b&gt;rules&lt;/b&gt;" ) << QStringList{} << QStringList{};
    QTest::newRow ( "escaped player text with link" ) << QString ( "Use &lt;b&gt;rules&lt;/b&gt; https://example.com" )
                                                      << QStringList{ "https://example.com" } << QStringList{ "https://example.com" };
}

void CTestChatDlg::Links()
{
    QFETCH ( QString, strInput );
    QFETCH ( QStringList, strLinks );
    QFETCH ( QStringList, strLabels );

    CChatDlg      ChatDlg;
    QTextBrowser* pChatWindow = ChatDlg.findChild<QTextBrowser*>();
    QVERIFY ( pChatWindow );

    ChatDlg.AddChatText ( strInput );

    QStringList strActualLinks;
    QStringList strActualLabels;
    for ( QTextBlock Block = pChatWindow->document()->begin(); Block.isValid(); Block = Block.next() )
    {
        for ( QTextBlock::iterator It = Block.begin(); !It.atEnd(); ++It )
        {
            const QTextFragment Fragment = It.fragment();
            if ( Fragment.charFormat().isAnchor() )
            {
                strActualLinks.append ( Fragment.charFormat().anchorHref() );
                strActualLabels.append ( Fragment.text() );
            }
        }
    }

    QCOMPARE ( strActualLinks, strLinks );
    QCOMPARE ( strActualLabels, strLabels );
    if ( strInput.contains ( "Use &lt;b&gt;" ) )
    {
        QVERIFY ( pChatWindow->toPlainText().contains ( "<b>rules</b>" ) );
    }
}

QTEST_MAIN ( CTestChatDlg )

#include "tst_chatdlg.moc"
