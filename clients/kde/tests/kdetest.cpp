#include "applog.h"
#include "clientrun.h"
#include "drawing.h"
#include "drawings.h"
#include "engine.h"
#include "messages.h"
#include "modellist.h"
#include "recorder.h"
#include "speechgate.h"
#include "speechmodel.h"
#include "steps.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QImage>
#include <QPainter>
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
    void initTestCase()
    {
        QVERIFY(m_state.isValid());
        qputenv("XDG_STATE_HOME", m_state.path().toUtf8());
    }

    void theLogSaysWhatFailedAndNotWhatWasSaid()
    {
        QTemporaryDir dir;
        Engine broken(script(dir, "echo 'Traceback: no model'\nexit 3\n"));
        QSignalSpy why(&broken, &Engine::failed);
        broken.ensure({u"openrouter:a/b"_s, u"OPENROUTER_API_KEY"_s, u"made-up"_s});
        QTRY_COMPARE(why.count(), 1);
        ClientRun run;
        QSignalSpy ended(&run, &ClientRun::ended);
        ClientRun::Options options;
        options.program = script(dir,
                                 "echo '{\"event\":\"heard\",\"text\":\"my secret\"}'\n"
                                 "echo '{\"event\":\"step\",\"line\":\"type \\\"my secret\\\"\",\"ok\":true}'\n"
                                 "echo '{\"event\":\"error\",\"message\":\"“my secret” did not run: no app\"}'\n"
                                 "echo '{\"event\":\"ended\",\"outcome\":\"failed\",\"message\":\"no answer\"}'\n");
        run.start(options, u"my secret"_s);
        QTRY_COMPARE(ended.count(), 1);
        QFile file(AppLog::path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray log = file.readAll();
        for (const char *line : {"engine: Traceback: no model", "engine: ended by itself, code 3", "request: heard 9 characters", "request: step type: ok", "request: error: “…” did not run: no app", "request: ended: failed no answer"}) {
            QVERIFY2(log.contains(line), log.constData());
        }
        QVERIFY(!log.contains("secret") && !log.contains("made-up"));
        QCOMPARE(file.permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    }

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
        // The brain asks the model before the user is done talking only when they want it.
        QCOMPARE(env.value(u"FREEFALL_PREPARE_EARLY"_s), u"0"_s);
        QCOMPARE(Engine::environment({.spec = u"a:b"_s, .prepareEarly = true}, u"t"_s).value(u"FREEFALL_PREPARE_EARLY"_s), u"1"_s);
        const auto local = Engine::environment({u"ollama:m"_s, {}, {}}, u"t"_s);
        QVERIFY(local.contains(u"FREEFALL_APP_KEYS"_s) && local.value(u"FREEFALL_APP_KEYS"_s).isEmpty());
        qunsetenv("OPENAI_API_KEY");
        qunsetenv("FREEFALL_OWNER_TOKEN");
    }

    void theEngineSaysHowALocalModelLoads()
    {
        QTemporaryDir dir;
        Engine engine(script(dir,
                             "[ \"$FREEFALL_WARM_MODEL\" = 1 ] || exit 1\n"
                             "echo 'model state: {\"state\": \"loading\"}'\n"
                             "echo 'model state: {\"state\": \"ready\", \"on_card\": 0.3}'\n"
                             "echo 'model state: {\"state\": \"ready\"}'\nsleep 5\n"));
        QSignalSpy loading(&engine, &Engine::modelLoading);
        QSignalSpy loaded(&engine, &Engine::modelLoaded);
        engine.ensure({u"ollama:m"_s, {}, {}});
        QTRY_COMPARE(loaded.count(), 2);
        QCOMPARE(loading.count(), 1);
        QCOMPARE(loaded.at(0).first().toDouble(), 0.3);
        QCOMPARE(loaded.at(1).first().toDouble(), 1.0);
    }

    void modelsTooBigForTheGraphicsCardComeLastAndSaySo()
    {
        const auto list = [](const QByteArray &card) {
            return ModelList::localModels("{\"servers\":[{\"vendor\":\"ollama\",\"models\":["
                                          "{\"id\":\"big\",\"spec\":\"ollama:big\",\"vision\":true,\"size\":24000000000},"
                                          "{\"id\":\"small\",\"spec\":\"ollama:small\",\"vision\":true,\"size\":3300000000}]}],"
                                          "\"graphics_memory\":" + card + "}");
        };
        const auto models = list("8589934592");
        QCOMPARE(models.first().name, u"small"_s);
        QVERIFY(!models.first().detail.contains(u"too big"_s));
        QVERIFY2(models.last().detail.contains(u"too big for your graphics card (8 GB)"_s), qPrintable(models.last().detail));
        QCOMPARE(list("null").first().name, u"big"_s);
    }

    void aHeadsetIsToldByItsName()
    {
        QVERIFY(Recorder::isBluetooth("bluez_input.AA:BB:CC"));
        QVERIFY(!Recorder::isBluetooth("alsa_input.pci-0000_00_1f.3"));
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
        QVERIFY(!args.contains(u"--screen"_s));
        ClientRun::Options second;
        second.screen = QPoint(-1920, 290);
        second.pickScreens = true;
        const auto there = ClientRun::arguments(second);
        QCOMPARE(there.at(there.indexOf(u"--screen"_s) + 1), u"-1920,290"_s);
        QVERIFY(there.contains(u"--pick-screens"_s));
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
                                     "echo '{\"event\":\"hello\",\"version\":2}'\n"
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

    void soundGoesOutWhileTheUserTalksAndWordsComeBack()
    {
        QTemporaryDir dir;
        ClientRun run;
        QSignalSpy words(&run, &ClientRun::words);
        QSignalSpy heard(&run, &ClientRun::heard);
        QSignalSpy ended(&run, &ClientRun::ended);
        run.prepare({.program = script(dir,
                                       "read first\n"
                                       "case \"$first\" in *'\"early\":true'*prepare*) ;; *) exit 1 ;; esac\n"
                                       "read sound\n"
                                       "case \"$sound\" in *'\"audio\":\"AQI=\"'*sound*) ;; *) exit 1 ;; esac\n"
                                       "echo '{\"event\":\"hearing\",\"text\":\"open\"}'\n"
                                       "read request\n"
                                       "case \"$request\" in *'\"text\":\"\"'*request*) ;; *) exit 1 ;; esac\n"
                                       "echo '{\"event\":\"heard\",\"text\":\"open downloads\",\"live\":true}'\n"
                                       "echo '{\"event\":\"ended\",\"outcome\":\"done\",\"message\":\"\"}'\n"),
                     .brainUrl = {},
                     .token = {}},
                    true);
        run.sound(QByteArrayLiteral("\1\2"));
        QVERIFY(words.wait(5000));
        QCOMPARE(words.first().first().toString(), u"open"_s);
        QCOMPARE(heard.count(), 0);
        run.request({}, {}); // all of the recording went ahead
        QVERIFY(ended.wait(5000));
        QCOMPARE(ended.first().first().toString(), u"done"_s);
        QCOMPARE(heard.first().at(0).toString(), u"open downloads"_s);
        QCOMPARE(heard.first().at(1).toBool(), true);
    }

    void earlierRequestsGoAlongUntilTheyAreForgotten()
    {
        QTemporaryDir dir;
        const ClientRun::Options options{.program = script(dir,
                                                           "read request\n"
                                                           "case \"$request\" in *'\"earlier\":\"opened it\"'*) o=done ;; *earlier*) o=error ;; *) o=stopped ;; esac\n"
                                                           "echo '{\"event\":\"ended\",\"outcome\":\"'$o'\",\"message\":\"\"}'\n"),
                                         .brainUrl = {},
                                         .token = {}};
        ClientRun run;
        for (const auto &[earlier, outcome] : {std::pair{u"opened it"_s, u"done"_s}, std::pair{QString(), u"stopped"_s}}) {
            QSignalSpy ended(&run, &ClientRun::ended);
            run.setEarlier(earlier);
            run.start(options, u"close it"_s);
            QVERIFY(ended.wait(5000));
            QCOMPARE(ended.first().first().toString(), outcome);
        }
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

    void theModelForClickingHasItsOwnCommandAndSaysWhenItIsThere()
    {
        QTemporaryDir dir;
        SpeechModel model(script(dir,
                                 "case \"$1 $2 $3\" in\n"
                                 "'local-model status ') echo 'ollama:h:4b ready'; echo 'ollama:h:9b missing' ;;\n"
                                 "'local-model install ollama:h:9b') echo 'progress 0.50'; echo ready ;;\n"
                                 "*) exit 1 ;; esac\n"),
                          u"local-model"_s);
        QSignalSpy changed(&model, &SpeechModel::changed);
        QSignalSpy installed(&model, &SpeechModel::installed);
        model.setSpec(u"ollama:h:4b"_s);
        QTRY_VERIFY(model.ready());
        changed.clear();
        model.setSpec(u"ollama:h:9b"_s);
        QTRY_VERIFY(changed.count() >= 3);
        QVERIFY(!model.ready());
        QCOMPARE(installed.count(), 0); // being there already is not news
        model.download();
        QTRY_COMPARE(installed.count(), 1);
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

    void drawingsFitTheScreenTheyAreFor()
    {
        const QVariantList frame{1000, 500};
        const QSizeF size(2000, 1000);
        const auto draw = [&](QVariantMap event) {
            event.insert(u"frame"_s, frame);
            return Drawing::from(event, size, QFont());
        };
        const auto box = draw({{u"shape"_s, u"box"_s}, {u"x"_s, 100}, {u"y"_s, 100}, {u"w"_s, 50}, {u"h"_s, 20}, {u"label"_s, u"Save"_s}, {u"color"_s, u"#11223380"_s}});
        QCOMPARE(box.lines.first().path.boundingRect(), QRectF(200, 200, 100, 40));
        QCOMPARE(box.lines.first().color, QColor(0x11, 0x22, 0x33, 0x80));
        QVERIFY(box.tags.first().rect.bottom() < 200);
        // At the edges, tags stay on the screen.
        const auto top = draw({{u"shape"_s, u"circle"_s}, {u"x"_s, 995}, {u"y"_s, 5}, {u"r"_s, 5}, {u"label"_s, u"The clock"_s}});
        QVERIFY(QRectF(QPointF(), size).contains(top.tags.first().rect));
        QVERIFY(top.tags.first().rect.top() > 20);
        for (const QString &shape : {u"arrow"_s, u"line"_s, u"step"_s, u"point"_s, u"label"_s, u"card"_s, u"text"_s, u"pen"_s, u"marker"_s, u"stroke"_s, u"ellipse"_s}) {
            const auto drawing = draw({{u"shape"_s, shape}, {u"x"_s, 10}, {u"y"_s, 10}, {u"w"_s, 9}, {u"h"_s, 9}, {u"x1"_s, 1}, {u"y1"_s, 1}, {u"x2"_s, 90}, {u"y2"_s, 90},
                                       {u"n"_s, 1}, {u"text"_s, u"Here"_s}, {u"moves"_s, QVariantList{QVariantList{5, 5}, QVariantList{9, 0}}},
                                       {u"pts"_s, QVariantList{QVariantList{1, 1}, QVariantList{30, 9}, QVariantList{50, 1}}}});
            QImage image(400, 400, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            drawing.paint(&painter, 0.5);
            painter.end();
            QVERIFY2(!drawing.bounds().isEmpty() && image != QImage(image.size(), image.format()), qPrintable(shape));
        }
        QVERIFY(Drawing::from({{u"shape"_s, u"box"_s}}, size, QFont()).bounds().isEmpty());
    }

    void drawingsAreReplacedErasedAndForgotten()
    {
        Drawings all;
        const auto box = [](int x, const QString &id = {}, bool keep = false) {
            return QVariantMap{{u"shape"_s, u"box"_s}, {u"x"_s, x}, {u"y"_s, 0}, {u"w"_s, 10}, {u"h"_s, 10}, {u"id"_s, id}, {u"keep"_s, keep}};
        };
        all.apply(box(0, u"a"_s), -1);
        all.apply(box(50, u"a"_s), -1);
        QCOMPARE(all.rowCount(), 1);
        all.apply(box(100), -1);
        all.apply({{u"shape"_s, u"erase"_s}, {u"x"_s, 90}, {u"y"_s, 0}, {u"w"_s, 40}, {u"h"_s, 40}}, -1);
        QCOMPARE(all.rowCount(), 1);
        all.apply({{u"shape"_s, u"erase"_s}, {u"id"_s, u"a"_s}}, -1);
        QCOMPARE(all.rowCount(), 0);
        all.apply(box(0, {}, true), 1);
        for (int i = 0; i < Drawings::most + 3; ++i) {
            all.apply(box(i), 1);
        }
        QCOMPARE(all.rowCount(), Drawings::most);
        QTRY_COMPARE(all.rowCount(), 1); // the kept one
        all.expire(0);
        QTRY_COMPARE(all.rowCount(), 0);
    }

    void theGateHearsTalkOverTheNoiseOfTheRoom()
    {
        // `ms` of noise with this peak, 24 kHz.
        const auto sound = [](int ms, int peak) {
            QList<qint16> samples(ms * 24);
            quint32 seed = 7;
            for (qint16 &sample : samples) {
                seed = seed * 1664525 + 1013904223;
                sample = qint16(int(seed >> 16) % (2 * peak + 1) - peak);
            }
            return QByteArray(reinterpret_cast<const char *>(samples.constData()), samples.size() * 2);
        };
        for (const int room : {0, 60, 600}) {
            SpeechGate gate(24000);
            const int voice = 6000;
            QCOMPARE(gate.feed(QByteArray(48000, '\0')), SpeechGate::Nothing); // waking up
            QCOMPARE(gate.feed(sound(2000, 60 + room)), SpeechGate::Nothing);
            QCOMPARE(gate.feed(sound(80, voice)), SpeechGate::Nothing); // a knock
            QCOMPARE(gate.feed(sound(1000, 60 + room)), SpeechGate::Nothing);
            QCOMPARE(gate.feed(sound(500, voice)), SpeechGate::Started);
            QCOMPARE(gate.feed(sound(700, 60 + room)), SpeechGate::Nothing); // a breath
            QCOMPARE(gate.feed(sound(500, voice)), SpeechGate::Nothing);
            QCOMPARE(gate.feed(sound(1400, 60 + room)), SpeechGate::Ended);
            QVERIFY(!gate.talking());
        }
        // A fan that comes on does not stay talk for ever.
        SpeechGate gate(24000);
        gate.feed(sound(2000, 30));
        QCOMPARE(gate.feed(sound(1000, 300)), SpeechGate::Started);
        QCOMPARE(gate.feed(sound(30000, 300)), SpeechGate::Ended);
    }

    void answersLoadNothing()
    {
        QCOMPARE(answerMarkdown(u"**Hi**\n![x](http://a/b) <img src=x>"_s), u"**Hi**  \n!\\[x](http://a/b) &lt;img src=x>"_s);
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

private:
    QTemporaryDir m_state; ///< the log goes here, not in the real home folder
};

QTEST_MAIN(KdeTest)
#include "kdetest.moc"
