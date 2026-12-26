#include "clientrun.h"
#include "engine.h"
#include "messages.h"
#include "modellist.h"
#include "recorder.h"
#include "speechmodel.h"
#include "steps.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
/// An executable shell script standing in for the brain or the client.
QString script(const QTemporaryDir &dir, const QByteArray &body)
{
    const QString path = dir.filePath(u"program"_s);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qFatal("cannot write the script");
    }
    file.write("#!/bin/sh\n" + body);
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}
}

class KdeTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void stepsReadAsWords()
    {
        QCOMPARE(describeStep(u"click 640 400"_s), u"Click at 640, 400"_s);
        QCOMPARE(describeStep(u"click 1 2 right"_s), u"Right-click at 1, 2"_s);
        QCOMPARE(describeStep(u"scroll 10 10 0 300"_s), u"Scroll down"_s);
        QCOMPARE(describeStep(u"scroll 10 10 0 -300"_s), u"Scroll up"_s);
        QCOMPARE(describeStep(u"type \"say \"hi\"\""_s), u"Type “say \"hi\"”"_s);
        QCOMPARE(describeStep(u"press ctrl+l"_s), u"Press ctrl+l"_s);
        QCOMPARE(describeStep(u"something new 1"_s), u"something new 1"_s);
    }

    void questionsKeepTheirReason()
    {
        QCOMPARE(describeQuestion(u"press space (button \"Delete (all)\")"_s), u"Press space (button \"Delete (all)\")"_s);
        QCOMPARE(describeQuestion(u"type \"a (b)\" (always asks: payment)"_s), u"Type “a (b)” (payment)"_s);
        QCOMPARE(describeQuestion(u"type \"a (b)\""_s), u"Type “a (b)”"_s);
        QCOMPARE(describeQuestion(u"press return"_s), u"Press return"_s);
    }

    void theBrainGetsOneKeyAndNoneFromTheShell()
    {
        const QString made = u"synthetic"_s;
        qputenv("OPENAI_API_KEY", made.toUtf8());
        qputenv("FREEFALL_OWNER_TOKEN", made.toUtf8());
        QVERIFY(!Engine::cleanEnvironment().contains(u"FREEFALL_OWNER_TOKEN"_s));
        const auto env = Engine::environment({u"openrouter:a/b"_s, u"OPENROUTER_API_KEY"_s, made}, u"t"_s);
        QVERIFY(!env.contains(u"OPENAI_API_KEY"_s));
        QCOMPARE(env.value(u"OPENROUTER_API_KEY"_s), made);
        QCOMPARE(env.value(u"FREEFALL_APP_KEYS"_s), u"OPENROUTER_API_KEY"_s);
        QCOMPARE(env.value(u"FREEFALL_OWNER_TOKEN"_s), u"t"_s);
        const auto local = Engine::environment({u"ollama:m"_s, {}, {}}, u"t"_s);
        QVERIFY(local.contains(u"FREEFALL_APP_KEYS"_s) && local.value(u"FREEFALL_APP_KEYS"_s).isEmpty());
        qunsetenv("OPENAI_API_KEY");
        qunsetenv("FREEFALL_OWNER_TOKEN");
    }

    void anEngineThatCannotStartSaysWhy()
    {
        Engine missing(u"/nonexistent/freefall"_s);
        QSignalSpy failed(&missing, &Engine::failed);
        missing.ensure({u"fake:demo"_s, {}, {}});
        QCOMPARE(failed.count(), 1);

        QTemporaryDir dir;
        Engine broken(script(dir, "echo 'error: no such model'\nexit 2\n"));
        QSignalSpy why(&broken, &Engine::failed);
        broken.ensure({u"fake:demo"_s, {}, {}});
        QVERIFY(why.wait(5000));
        QCOMPARE(why.first().first().toString(), u"no such model"_s);
    }

    void theRequestIsNotOnTheCommandLineAndOnlyTheSwitchActs()
    {
        const QStringList args = ClientRun::arguments({.program = {}, .brainUrl = u"ws://x"_s, .token = u"secret"_s, .fakeScreen = true, .maxWidth = 1280});
        QCOMPARE(args.first(), u"app"_s);
        QCOMPARE(args.at(args.indexOf(u"--mode"_s) + 1), u"dry-run"_s);
        QVERIFY(args.contains(u"--fake"_s) && args.contains(u"1280"_s));
        const QStringList acts = ClientRun::arguments({.program = {}, .brainUrl = u"ws://x"_s, .token = {}, .act = true});
        QCOMPARE(acts.at(acts.indexOf(u"--mode"_s) + 1), u"drive"_s);
        QVERIFY(!args.contains(u"--yes"_s) && !args.contains(u"secret"_s));
    }

    void aRunPassesItsEventsOnAndEndsOnce()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy session(&run, &ClientRun::session);
        QSignalSpy state(&run, &ClientRun::stateChanged);
        QSignalSpy step(&run, &ClientRun::step);
        QSignalSpy ended(&run, &ClientRun::ended);
        QSignalSpy summary(&run, &ClientRun::summarized);
        run.start({.program = script(dir,
                                     "read request\n"
                                     "echo '{\"event\":\"hello\",\"version\":1}'\n"
                                     "echo '{\"event\":\"session\",\"recipients\":[\"OpenRouter\"]}'\n"
                                     "echo '{\"event\":\"state\",\"state\":\"waiting_for_consent\"}'\n"
                                     "read answer\n"
                                     "case \"$answer\" in *true*) ;; *) exit 1 ;; esac\n"
                                     "echo '{\"event\":\"step\",\"line\":\"click 1 2\",\"ok\":true,\"error\":null}'\n"
                                     "echo '{\"event\":\"summary\",\"text\":\"Clicked it.\"}'\n"
                                     "echo '{\"event\":\"ended\",\"outcome\":\"done\",\"message\":\"\"}'\n"),
                   .brainUrl = {},
                   .token = {}},
                  u"hi"_s);
        QVERIFY(state.wait(5000));
        QCOMPARE(session.first().first().toStringList(), QStringList{u"OpenRouter"_s});
        run.answerConsent(true);
        QVERIFY(ended.wait(5000));
        QCOMPARE(step.first().first().toString(), u"click 1 2"_s);
        QCOMPARE(summary.first().first().toString(), u"Clicked it."_s);
        QCOMPARE(ended.first().first().toString(), u"done"_s);
        QVERIFY(!run.isRunning());
        QTest::qWait(200);
        QCOMPARE(ended.count(), 1);
    }

    void aRecordingGoesOutAsAudioAndComesBackAsWords()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy heard(&run, &ClientRun::heard);
        QSignalSpy ended(&run, &ClientRun::ended);
        run.start({.program = script(dir,
                                     "read request\n"
                                     "case \"$request\" in *text*) exit 1 ;; *'\"audio\":\"AQID\"'*) ;; *) exit 1 ;; esac\n"
                                     "echo '{\"event\":\"heard\",\"text\":\"open downloads\"}'\n"
                                     "echo '{\"event\":\"ended\",\"outcome\":\"done\",\"message\":\"\"}'\n"),
                   .brainUrl = {},
                   .token = {}},
                  {},
                  QByteArrayLiteral("\1\2\3"));
        QVERIFY(ended.wait(5000));
        QCOMPARE(ended.first().first().toString(), u"done"_s);
        QCOMPARE(heard.first().first().toString(), u"open downloads"_s);
    }

    void aPreparedRunGetsItsRequestLater()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy state(&run, &ClientRun::stateChanged);
        QSignalSpy ended(&run, &ClientRun::ended);
        run.prepare({.program = script(dir,
                                       "read first\n"
                                       "case \"$first\" in *prepare*) ;; *) exit 1 ;; esac\n"
                                       "echo '{\"event\":\"state\",\"state\":\"ready\"}'\n"
                                       "read request\n"
                                       "case \"$request\" in *'\"audio\":\"AQID\"'*) ;; *) exit 1 ;; esac\n"
                                       "echo '{\"event\":\"ended\",\"outcome\":\"done\",\"message\":\"\"}'\n"),
                     .brainUrl = {},
                     .token = {}});
        QVERIFY(state.wait(5000));
        run.request({}, QByteArrayLiteral("\1\2\3"));
        QVERIFY(ended.wait(5000));
        QCOMPARE(ended.first().first().toString(), u"done"_s);
    }

    void theLevelFollowsTheVoice()
    {
        const auto tone = [](qint16 height) {
            const QList<qint16> samples(480, height);
            return Recorder::levelOf(QByteArray(reinterpret_cast<const char *>(samples.constData()), samples.size() * 2));
        };
        QCOMPARE(Recorder::levelOf({}), 0.0);
        QCOMPARE(tone(0), 0.0);
        QVERIFY(tone(100) > 0 && tone(100) < tone(5000) && tone(5000) < 1.0);
    }

    void aSpeechModelIsDownloadedAndCheckedByTheBrain()
    {
        QTemporaryDir dir;
        SpeechModel model(script(dir,
                                 "case \"$2 $3\" in\n"
                                 "'status ') echo 'parakeet:v3 ready'; echo 'whisper:small missing' ;;\n"
                                 "'install whisper:small') echo 'progress 0.50'; echo ready ;;\n"
                                 "'remove whisper:small') echo 'error it is in use'; exit 1 ;;\n"
                                 "*) exit 1 ;; esac\n"));
        QSignalSpy changed(&model, &SpeechModel::changed);
        model.setSpec(u"whisper:small"_s);
        QTRY_VERIFY(changed.count() >= 3);
        QVERIFY(!model.ready() && model.problem().isEmpty());
        model.download();
        QVERIFY(model.downloading());
        QTRY_VERIFY(model.ready() && !model.downloading());
        model.remove();
        QTRY_COMPARE(model.problem(), u"it is in use"_s);
        QVERIFY(model.ready());
    }

    void aQuestionGoesOutWithItsAnswer()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy asked(&run, &ClientRun::confirmNeeded);
        QSignalSpy said(&run, &ClientRun::said);
        QSignalSpy ended(&run, &ClientRun::ended);
        run.start({.program = script(dir,
                                     "read request\n"
                                     "echo '{\"event\":\"confirm\",\"id\":\"k1\",\"summary\":\"press return\",\"typing\":true}'\n"
                                     "read answer\n"
                                     "case \"$answer\" in *'\"allow_typing\":true'*'\"approve\":true'*'\"id\":\"k1\"'*) echo '{\"event\":\"say\",\"text\":\"ok\"}' ;; esac\n"
                                     "echo '{\"event\":\"ended\",\"outcome\":\"done\",\"message\":\"\"}'\n"),
                   .brainUrl = {},
                   .token = {}},
                  u"hi"_s);
        QVERIFY(asked.wait(5000));
        QCOMPARE(asked.first(), (QVariantList{u"k1"_s, u"press return"_s, true}));
        run.answerConfirm(u"k1"_s, true, true);
        QVERIFY(ended.wait(5000));
        QCOMPARE(said.count(), 1);
    }

    void stopEndsAClientThatDoesNotAnswer()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy ended(&run, &ClientRun::ended);
        run.start({.program = script(dir, "exec sleep 30\n"), .brainUrl = {}, .token = {}}, u"hi"_s);
        run.stop();
        QVERIFY(ended.wait(5000));
        QCOMPARE(ended.first().first().toString(), u"stopped"_s);
    }

    void aClientThatDiesOrIsMissingFails()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy ended(&run, &ClientRun::ended);
        run.start({.program = script(dir, "echo 'no graphical session' >&2\nexit 2\n"), .brainUrl = {}, .token = {}}, u"hi"_s);
        QVERIFY(ended.wait(5000));
        QCOMPARE(ended.last().at(1).toString(), u"no graphical session"_s);
        run.start({.program = u"/nonexistent/client"_s, .brainUrl = {}, .token = {}}, u"hi"_s);
        QTRY_COMPARE(ended.count(), 2);
        QCOMPARE(ended.last().first().toString(), u"failed"_s);
    }

    void theRecommendedModelComesFirst()
    {
        const auto models = ModelList::openRouterModels(R"({"models":[{"id":"a/b","name":"B"},{"id":"anthropic/claude-haiku-5.5","name":""},{"name":"no id"},{"id":"a/b:batch","name":"B batch"}]})");
        QCOMPARE(models.size(), 2);
        QCOMPARE(models.first().spec, ModelList::recommendedOpenRouter());
        QCOMPARE(models.last().name, u"B"_s);
        QVERIFY(ModelList::openRouterModels("junk").isEmpty());
    }

    void localModelsStayLocalAndCanSee()
    {
        const auto models = ModelList::localModels(R"({"servers":[{"vendor":"ollama","models":[
            {"id":"sees","spec":"ollama:sees","vision":true,"size":3300000000,"remote":false},
            {"id":"blind","spec":"ollama:blind","vision":false,"size":1,"remote":false},
            {"id":"cloud","spec":"ollama:cloud","vision":true,"size":null,"remote":true},
            {"id":"unsaid","spec":"ollama:unsaid","vision":null,"size":null,"remote":false}]}]})");
        QCOMPARE(models.size(), 2);
        QCOMPARE(models.first().spec, u"ollama:sees"_s);
        QVERIFY(models.first().detail.contains(u"3.3"_s));
        QCOMPARE(models.last().spec, u"ollama:unsaid"_s);
    }

    void messagesKeepTheNewest()
    {
        Messages messages;
        for (int i = 0; i < 501; ++i) {
            messages.add(Messages::Note, QString::number(i));
        }
        QCOMPARE(messages.rowCount(), 500);
        QCOMPARE(messages.index(0).data(Messages::TextRole).toString(), u"1"_s);
        messages.clear();
        QCOMPARE(messages.rowCount(), 0);
    }
};

QTEST_GUILESS_MAIN(KdeTest)
#include "kdetest.moc"
