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
#include <QUrlQuery>
#include "chatdlg.h"

class CTestChatDlg : public QObject
{
    Q_OBJECT

private slots:
    void Links_data();
    void Links();
    void ExplicitAnchorUrlComponents();
};

void CTestChatDlg::Links_data()
{
    QTest::addColumn<QString> ( "strInput" );
    QTest::addColumn<QStringList> ( "strLinks" );
    QTest::addColumn<QStringList> ( "strLabels" );
    QTest::addColumn<QString> ( "strVisibleText" );

    QTest::newRow ( "closing paragraph tag" ) << QString ( "<p>Rules at https://example.com/rules</p>" ) << QStringList{ "https://example.com/rules" }
                                              << QStringList{ "https://example.com/rules" } << QString ( "Rules at https://example.com/rules" );
    QTest::newRow ( "line break tag" ) << QString ( "Rules and schedule: https://example.com<br>Have fun!" ) << QStringList{ "https://example.com" }
                                       << QStringList{ "https://example.com" } << QString ( "Rules and schedule: https://example.com\nHave fun!" );
    QTest::newRow ( "opening tag" ) << QString ( "https://example.com<b>bold</b>" ) << QStringList{ "https://example.com" }
                                    << QStringList{ "https://example.com" } << QString ( "https://example.combold" );
    QTest::newRow ( "greater than" ) << QString ( "<p>https://example.com>tail</p>" ) << QStringList{ "https://example.com" }
                                     << QStringList{ "https://example.com" } << QString ( "https://example.com>tail" );
    QTest::newRow ( "quote" ) << QString ( "https://example.com\"tail" ) << QStringList{ "https://example.com" }
                              << QStringList{ "https://example.com" } << QString ( "https://example.com\"tail" );
    QTest::newRow ( "punctuation" ) << QString ( "http://example.com/a?b=c, https://example.org/rules! https://example.net/?." )
                                    << QStringList{ "http://example.com/a?b=c", "https://example.org/rules", "https://example.net/" }
                                    << QStringList{ "http://example.com/a?b=c", "https://example.org/rules", "https://example.net/" }
                                    << QString ( "http://example.com/a?b=c, https://example.org/rules! https://example.net/?." );
    QTest::newRow ( "whitespace" ) << QString ( "https://example.com\nhttps://example.org" )
                                   << QStringList{ "https://example.com", "https://example.org" }
                                   << QStringList{ "https://example.com", "https://example.org" }
                                   << QString ( "https://example.com https://example.org" );
    QTest::newRow ( "explicit anchor" ) << QString ( "<a href=\"https://example.com\">rules</a> https://example.org" )
                                        << QStringList{ "https://example.com" } << QStringList{ "rules" } << QString ( "rules https://example.org" );
    QTest::newRow ( "uppercase explicit anchor" ) << QString ( "<a HREF=\"https://example.com\">rules</a> https://example.org" )
                                                  << QStringList{ "https://example.com" } << QStringList{ "rules" }
                                                  << QString ( "rules https://example.org" );
    QTest::newRow ( "mixed case explicit anchor" ) << QString ( "<a HrEf = \"https://example.com\">rules</a> https://example.org" )
                                                   << QStringList{ "https://example.com" } << QStringList{ "rules" }
                                                   << QString ( "rules https://example.org" );
    QTest::newRow ( "uppercase source attribute" ) << QString ( "<img SRC=\"https://example.com/image.png\"> https://example.org" ) << QStringList{}
                                                   << QStringList{} << QString ( QChar::ObjectReplacementCharacter ) + " https://example.org";
    QTest::newRow ( "mixed case source attribute" )
        << QString ( "<img SrC = \"https://example.com/image.png\"> https://example.org" ) << QStringList{} << QStringList{}
        << QString ( QChar::ObjectReplacementCharacter ) + " https://example.org";
    QTest::newRow ( "player uppercase SRC query key" )
        << QString ( "https://example.com/?SRC=mail" ).toHtmlEscaped() << QStringList{ "https://example.com/?SRC=mail" }
        << QStringList{ "https://example.com/?SRC=mail" } << QString ( "https://example.com/?SRC=mail" );
    QTest::newRow ( "player uppercase HREF query key" )
        << QString ( "https://example.com/?HREF=mail" ).toHtmlEscaped() << QStringList{ "https://example.com/?HREF=mail" }
        << QStringList{ "https://example.com/?HREF=mail" } << QString ( "https://example.com/?HREF=mail" );
    QTest::newRow ( "player text that looks like an attribute" )
        << QString ( "SRC=mail https://example.com" ).toHtmlEscaped() << QStringList{ "https://example.com" } << QStringList{ "https://example.com" }
        << QString ( "SRC=mail https://example.com" );
    QTest::newRow ( "data_href is not href" ) << QString ( "data_href=mail https://example.org" ) << QStringList{ "https://example.org" }
                                              << QStringList{ "https://example.org" } << QString ( "data_href=mail https://example.org" );
    QTest::newRow ( "attribute text inside a quoted value" )
        << QString ( "<p title=\"example href=mail\">rules</p> https://example.org" ) << QStringList{ "https://example.org" }
        << QStringList{ "https://example.org" } << QString ( "rules\nhttps://example.org" );
    QTest::newRow ( "tag text inside a quoted value" )
        << QString ( "<p title='<a href=\"https://example.com\">'>rules</p> https://example.org" ) << QStringList{ "https://example.org" }
        << QStringList{ "https://example.org" } << QString ( "rules\nhttps://example.org" );
    QTest::newRow ( "explicit anchor after other attributes" )
        << QString ( "<a title='a > b' data-id=\"x\" HREF=\"https://example.com\">rules</a> https://example.org" )
        << QStringList{ "https://example.com" } << QStringList{ "rules" } << QString ( "rules https://example.org" );
    QTest::newRow ( "escaped player text" ) << QString ( "Use &lt;b&gt;rules&lt;/b&gt;" ) << QStringList{} << QStringList{}
                                            << QString ( "Use <b>rules</b>" );
    QTest::newRow ( "escaped player text with link" )
        << QString ( "Use &lt;b&gt;rules&lt;/b&gt; https://example.com" ) << QStringList{ "https://example.com" }
        << QStringList{ "https://example.com" } << QString ( "Use <b>rules</b> https://example.com" );
    QTest::newRow ( "player quoted link" ) << QString ( "\"https://example.com/a\"" ).toHtmlEscaped() << QStringList{ "https://example.com/a" }
                                           << QStringList{ "https://example.com/a" } << QString ( "\"https://example.com/a\"" );
    QTest::newRow ( "player angle-bracketed link" ) << QString ( "<https://example.com/a>" ).toHtmlEscaped() << QStringList{ "https://example.com/a" }
                                                    << QStringList{ "https://example.com/a" } << QString ( "<https://example.com/a>" );
    QTest::newRow ( "player link followed by escaped less than" )
        << QString ( "https://example.com/a<b" ).toHtmlEscaped() << QStringList{ "https://example.com/a" } << QStringList{ "https://example.com/a" }
        << QString ( "https://example.com/a<b" );
    QTest::newRow ( "player link with bare quote inside" )
        << QString ( "https://example.com/?q=\"foo\"bar" ).toHtmlEscaped() << QStringList{ "https://example.com/?q" }
        << QStringList{ "https://example.com/?q" } << QString ( "https://example.com/?q=\"foo\"bar" );
    QTest::newRow ( "player link with encoded quote" )
        << QString ( "https://example.com/?q=%22foo%22bar" ).toHtmlEscaped() << QStringList{ "https://example.com/?q=%22foo%22bar" }
        << QStringList{ "https://example.com/?q=%22foo%22bar" } << QString ( "https://example.com/?q=%22foo%22bar" );
    QTest::newRow ( "player link with ampersand" ) << QString ( "https://example.com/?a=1&b=2" ).toHtmlEscaped()
                                                   << QStringList{ "https://example.com/?a=1&b=2" } << QStringList{ "https://example.com/?a=1&b=2" }
                                                   << QString ( "https://example.com/?a=1&b=2" );
    QTest::newRow ( "player link with literal entity text" )
        << QString ( "https://example.com/a&lt;tail" ).toHtmlEscaped() << QStringList{ "https://example.com/a&lt;tail" }
        << QStringList{ "https://example.com/a&lt;tail" } << QString ( "https://example.com/a&lt;tail" );
    QTest::newRow ( "explicit anchor with escaped ampersand" )
        << QString ( "<a href=\"https://example.com/?a=1&amp;b=2\">rules</a>" ) << QStringList{ "https://example.com/?a=1&b=2" }
        << QStringList{ "rules" } << QString ( "rules" );
}

void CTestChatDlg::Links()
{
    QFETCH ( QString, strInput );
    QFETCH ( QStringList, strLinks );
    QFETCH ( QStringList, strLabels );
    QFETCH ( QString, strVisibleText );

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
    QCOMPARE ( pChatWindow->toPlainText(), strVisibleText );
}

void CTestChatDlg::ExplicitAnchorUrlComponents()
{
    CChatDlg      ChatDlg;
    QTextBrowser* pChatWindow = ChatDlg.findChild<QTextBrowser*>();
    QVERIFY ( pChatWindow );
    QVERIFY ( QObject::disconnect ( pChatWindow, &QTextBrowser::anchorClicked, &ChatDlg, &CChatDlg::OnAnchorClicked ) );
    QSignalSpy AnchorClicks ( pChatWindow, &QTextBrowser::anchorClicked );

    ChatDlg.AddChatText ( "<a href=\"https://welcome.com/hello%20&quot;world&quot;?message=Good%20morning&param=1\">link</a>" );
    ChatDlg.show();
    QVERIFY ( QTest::qWaitForWindowExposed ( &ChatDlg ) );

    QTextCursor Cursor ( pChatWindow->document() );
    Cursor.setPosition ( 2 );
    QTest::mouseClick ( pChatWindow->viewport(), Qt::LeftButton, Qt::NoModifier, pChatWindow->cursorRect ( Cursor ).center() );

    QCOMPARE ( AnchorClicks.count(), 1 );
    const QUrl Url = AnchorClicks.at ( 0 ).at ( 0 ).toUrl();
    QCOMPARE ( Url.scheme(), QString ( "https" ) );
    QCOMPARE ( Url.host(), QString ( "welcome.com" ) );
    QCOMPARE ( Url.path(), QString ( "/hello \"world\"" ) );

    const QUrlQuery Query ( Url );
    QCOMPARE ( Query.queryItemValue ( "message" ), QString ( "Good morning" ) );
    QCOMPARE ( Query.queryItemValue ( "param" ), QString ( "1" ) );
    QCOMPARE ( Url.toEncoded(), QByteArray ( "https://welcome.com/hello%20%22world%22?message=Good%20morning&param=1" ) );
}

QTEST_MAIN ( CTestChatDlg )

#include "tst_chatdlg.moc"
