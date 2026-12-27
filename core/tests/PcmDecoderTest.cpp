#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <cmath>
#include <numbers>

#include "AudioPlayer.h"
#include "CalibrationSignal.h"
#include "FakeUpstream.h"
#include "NetworkPool.h"
#include "PcmDecoder.h"
#include "ProxyRouting.h"
#include "StreamDownload.h"
#include "Speakers.h"

namespace Tests {

namespace {

using Playback::PcmDecoder;

QByteArray stereoPcm(int frames)
{
    QByteArray pcm;
    QDataStream stream(&pcm, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    for (int i = 0; i < frames; ++i)
        stream << qint16(i % 32767 - 16384) << qint16(12345 - (i * 3 % 31337));
    return pcm;
}

QByteArray wave(const QByteArray& pcm, quint32 rate, quint16 channels = 2)
{
    QByteArray header;
    QDataStream stream(&header, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + pcm.size());
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << channels << rate << quint32(rate * channels * 2) << quint16(channels * 2) << quint16(16);
    stream.writeRawData("data", 4);
    stream << quint32(pcm.size());
    return header + pcm;
}

bool writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

} // namespace

class PcmDecoderTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { Net::bypassProxyForLoopback(); }

    void decodesBitExactlyAndReadsRanges()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const int frames = PcmDecoder::sampleRate + 123;
        const QByteArray pcm = stereoPcm(frames);
        const QString path = directory.filePath(QStringLiteral("source.wav"));
        QVERIFY(writeFile(path, wave(pcm, PcmDecoder::sampleRate)));

        PcmDecoder decoder(directory.path());
        QSignalSpy completed(&decoder, &PcmDecoder::completed);
        QSignalSpy failed(&decoder, &PcmDecoder::failed);
        decoder.decodeFile(path);
        QVERIFY(!decoder.totalFrames());
        QTRY_COMPARE(completed.size() + failed.size(), 1);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));
        QCOMPARE(decoder.totalFrames(), std::optional<qint64>(frames));
        QCOMPARE(decoder.availableFrames(), frames);
        QCOMPARE(decoder.readFrames(0, frames), pcm);
        QCOMPARE(decoder.readFrames(611, 150), pcm.mid(611 * 4, 150 * 4));
        QCOMPARE(decoder.readFrames(frames - 13, 100), pcm.right(13 * 4));
        QVERIFY(decoder.readFrames(frames, 1).isEmpty());
        QVERIFY(decoder.readFrames(-1, 1).isEmpty());
        QVERIFY(decoder.readFrames(0, 0).isEmpty());
    }

    void resamplesTo48kHz()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QByteArray pcm;
        QDataStream stream(&pcm, QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        for (int i = 0; i < 44100; ++i)
            stream << qint16(6000) << qint16(-13000);
        const QString path = directory.filePath(QStringLiteral("source.wav"));
        QVERIFY(writeFile(path, wave(pcm, 44100)));

        PcmDecoder decoder(directory.path());
        QSignalSpy completed(&decoder, &PcmDecoder::completed);
        QSignalSpy failed(&decoder, &PcmDecoder::failed);
        decoder.decodeFile(path);
        QTRY_COMPARE(completed.size() + failed.size(), 1);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));
        QCOMPARE(decoder.availableFrames(), PcmDecoder::sampleRate);
        // Verify both channel values away from the resampler's edges.
        const auto centre = decoder.readFrames(20000, 1);
        QCOMPARE(centre.size(), 4);
        QVERIFY(qAbs(qFromLittleEndian<qint16>(centre.constData()) - 6000) <= 2);
        QVERIFY(qAbs(qFromLittleEndian<qint16>(centre.constData() + 2) + 13000) <= 2);
    }

    void readsFromAGrowingDownload()
    {
        FakeUpstream upstream;
        const QString track = QStringLiteral("/track");
        const QByteArray pcm = stereoPcm(PcmDecoder::sampleRate * 24);
        upstream.bodies.insert(track, wave(pcm, PcmDecoder::sampleRate));
        upstream.maxAnswerBytes = 2 * 1024 * 1024;
        upstream.held.insert(track);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Playback::NetworkPool pool;
        Playback::StreamDownload download(pool, directory.filePath(QStringLiteral("download.part")));
        download.setSource({ QUrl(upstream.url(track)), QNetworkProxy(QNetworkProxy::NoProxy), { } });
        download.start();
        PcmDecoder decoder(directory.path());
        QSignalSpy progressed(&decoder, &PcmDecoder::progressed);
        QSignalSpy completed(&decoder, &PcmDecoder::completed);
        QSignalSpy failed(&decoder, &PcmDecoder::failed);
        decoder.decodeDownload(&download);
        QTRY_COMPARE(upstream.requests.size(), 1);
        upstream.release(track);
        upstream.held.insert(track);

        QTRY_VERIFY(!progressed.isEmpty() || !failed.isEmpty());
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));
        QVERIFY(!download.isComplete());
        QVERIFY(!decoder.totalFrames());
        const qint64 lastAvailable = decoder.availableFrames();
        QVERIFY(lastAvailable > 250);
        QCOMPARE(decoder.readFrames(lastAvailable - 250, 500), pcm.mid((lastAvailable - 250) * 4, 250 * 4));

        upstream.release(track);
        QTRY_COMPARE(completed.size() + failed.size(), 1);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));
        QCOMPARE(decoder.availableFrames(), pcm.size() / 4);
        QCOMPARE(decoder.readFrames(lastAvailable - 250, 500), pcm.mid((lastAvailable - 250) * 4, 500 * 4));
        QVERIFY(download.isComplete());
    }

    void cancelsAWaitingDownloadAndRemovesItsFile()
    {
        FakeUpstream upstream;
        const QString track = QStringLiteral("/track");
        upstream.bodies.insert(track, wave(stereoPcm(PcmDecoder::sampleRate * 10), PcmDecoder::sampleRate));
        upstream.stallAfter.insert(track, 1024 * 1024);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Playback::NetworkPool pool;
        Playback::StreamDownload download(pool, directory.filePath(QStringLiteral("download.part")));
        download.setSource({ QUrl(upstream.url(track)), QNetworkProxy(QNetworkProxy::NoProxy), { } });
        download.start();
        PcmDecoder decoder(directory.path());
        QSignalSpy completed(&decoder, &PcmDecoder::completed);
        QSignalSpy failed(&decoder, &PcmDecoder::failed);
        decoder.decodeDownload(&download);
        QTRY_VERIFY(decoder.availableFrames() > 0 || !failed.isEmpty());
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));

        QElapsedTimer cancelTime;
        cancelTime.start();
        decoder.cancel();
        QVERIFY(cancelTime.elapsed() < 1000);
        QCOMPARE(decoder.availableFrames(), 0);
        QVERIFY(!decoder.totalFrames());
        QVERIFY(QDir(directory.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
        QCoreApplication::processEvents();
        QVERIFY(completed.isEmpty());
        QVERIFY(failed.isEmpty());
    }

    // mpv logs errors about the junk and plays on; so must the decoder.
    void damagedMiddleIsNoFailure()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        // MPEG-1 Layer III, 128 kbps, 48 kHz, stereo: 384-byte frames of
        // silence (all-zero side information).
        const QByteArray frame = QByteArray::fromHex("fffb9400") + QByteArray(380, '\0');
        const QString path = directory.filePath(QStringLiteral("source.mp3"));
        QVERIFY(writeFile(path, frame.repeated(200) + QByteArray(1500, 'x') + frame.repeated(200)));
        PcmDecoder decoder(directory.path());
        QSignalSpy completed(&decoder, &PcmDecoder::completed);
        QSignalSpy failed(&decoder, &PcmDecoder::failed);
        decoder.decodeFile(path);
        QTRY_COMPARE(completed.size() + failed.size(), 1);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.isEmpty() ? QString() : failed.first().first().toString()));
        QVERIFY(decoder.availableFrames() > 1152 * 390);
    }

    void brokenFileFailsAndDecoderCanBeReused()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("source.wav"));
        QVERIFY(writeFile(path, QByteArray(4096, 'x')));
        PcmDecoder decoder(directory.path());
        QSignalSpy completed(&decoder, &PcmDecoder::completed);
        QSignalSpy failed(&decoder, &PcmDecoder::failed);
        decoder.decodeFile(path);
        QTRY_COMPARE(completed.size() + failed.size(), 1);
        QCOMPARE(failed.size(), 1);
        QVERIFY(!decoder.totalFrames());
        QVERIFY(QDir(directory.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

        QVERIFY(writeFile(path, wave(stereoPcm(2000), PcmDecoder::sampleRate)));
        decoder.decodeFile(path);
        QTRY_COMPARE(completed.size() + failed.size(), 2);
        QCOMPARE(completed.size(), 1);
        QCOMPARE(decoder.availableFrames(), 2000);
    }

    void playsTheRoomMix_data()
    {
        QTest::addColumn<QString>("place");
        QTest::addColumn<int>("channels");
        QTest::addColumn<double>("leftGain");
        QTest::addColumn<double>("rightGain");
        QTest::addColumn<bool>("leave");
        QTest::addColumn<int>("trim");
        QTest::newRow("rear difference") << QString("rear") << 2 << 0.45 << 0.45 << false << 100;
        QTest::newRow("front mono") << QString("front") << 2 << 0.25 << 0.25 << false << 100;
        QTest::newRow("mono source in rear cancels") << QString("rear") << 1 << 0.0 << 0.0 << false << 100;
        QTest::newRow("multichannel center downmix") << QString("front") << 6 << 0.0 << 0.0 << false << 100;
        QTest::newRow("low-pass rejects the test frequency") << QString("subwoofer") << 2 << 0.0 << 0.0 << false << 100;
        QTest::newRow("master and trim") << QString("front") << 2 << 0.25 << 0.25 << false << 57;
        QTest::newRow("last speaker left") << QString("rear") << 2 << 1.0 << 0.5 << true << 57;
    }

    void playsTheRoomMix()
    {
        QFETCH(QString, place);
        QFETCH(int, channels);
        QFETCH(double, leftGain);
        QFETCH(double, rightGain);
        QFETCH(bool, leave);
        QFETCH(int, trim);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString cwd = QDir::currentPath();
        QVERIFY(QDir::setCurrent(directory.path()));
        const auto restore = qScopeGuard([&] { QDir::setCurrent(cwd); });

        constexpr int amplitude = 12000;
        constexpr int rate = 48000;
        QByteArray pcm;
        QDataStream samples(&pcm, QIODevice::WriteOnly);
        samples.setByteOrder(QDataStream::LittleEndian);
        for (int frame = 0; frame < rate; ++frame) {
            const qint16 sample = qRound(amplitude * std::sin(2 * std::numbers::pi * frame / 32));
            if (channels == 6) {
                // The center would be lost if pan just selected the first
                // two inputs from the source.
                samples << qint16(0) << qint16(0) << sample << qint16(0) << qint16(0) << qint16(0);
            } else {
                samples << sample;
                if (channels == 2)
                    samples << qint16(-sample / 2);
            }
        }
        const auto input = directory.filePath("input.wav");
        QVERIFY(writeFile(input, wave(pcm, rate, channels)));
        {
            Playback::AudioPlayer player(nullptr, "pcm");
            WebRemote::Speakers speakers(player);
            speakers.setAllowed(true);
            speakers.setOwnPlace(place);
            speakers.setOwnTrim(trim);
            if (trim != 100)
                player.setVolume(83);
            QVERIFY(speakers.configure("test-client", { { "on", true } }, true));
            // Into a file, the silence after the end would go on until the
            // disk is full.
            player.setContinuousOutput(false);
            if (trim != 100)
                QTest::qWait(65);
            if (leave) {
                speakers.leave("test-client");
                QTest::qWait(65);
            }
            // Add the analyzer after placing the speaker; it still goes first.
            player.setLevelsEnabled(true);
            QSignalSpy eof(&player, &Playback::AudioPlayer::endOfFile);
            player.play(input, "Room mix test");
            QTRY_COMPARE(eof.size(), 1);
        }

        QFile dumped(directory.filePath("audiodump.wav"));
        QVERIFY(dumped.open(QIODevice::ReadOnly));
        const QByteArray bytes = dumped.readAll();
        const qsizetype data = bytes.indexOf("data");
        QVERIFY(data > 0);
        const QByteArrayView frames = QByteArrayView(bytes).sliced(data + 8);
        QVERIFY(frames.size() >= rate * 4 / 2);
        std::array<double, 2> peak { };
        for (qsizetype frame = rate / 4; frame < rate / 2; ++frame) {
            for (qsizetype channel = 0; channel < 2; ++channel) {
                const double sample = qFromLittleEndian<qint16>(frames.data() + 4 * frame + 2 * channel);
                peak[channel] = qMax(peak[channel], qAbs(sample) / amplitude);
            }
        }
        if (channels == 6) {
            QVERIFY(peak[0] > 0.15);
            QCOMPARE(peak[0], peak[1]);
        } else {
            const auto masterGain = WebRemote::speakerVolumeGain(trim == 100 ? 100 : 83);
            const auto trimGain = WebRemote::speakerVolumeGain(leave ? 100 : trim);
            QCOMPARE_LT(qAbs(peak[0] - leftGain * masterGain * trimGain), 0.002);
            QCOMPARE_LT(qAbs(peak[1] - rightGain * masterGain * trimGain), 0.002);
        }
    }

    void chirpsUseTrackTimestampsAfterSeek()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto cwd = QDir::currentPath();
        QVERIFY(QDir::setCurrent(directory.path()));
        const auto restore = qScopeGuard([&] { QDir::setCurrent(cwd); });
        using Signal = WebRemote::CalibrationSignal;
        const auto input = directory.filePath("source.wav");
        constexpr int rate = 48000;
        constexpr int calibrationVolume = 130;
        QVERIFY(writeFile(input, wave(QByteArray(24 * rate * 4, '\0'), rate)));
        const Signal signal({ {}, {} }, 3);
        {
            Playback::AudioPlayer player(nullptr, "pcm");
            player.setVolume(0);
            player.setSpeakerTrim(0);
            QSignalSpy eof(&player, &Playback::AudioPlayer::endOfFile);
            player.play(input, "Chirp test");
            player.pause();
            QTRY_VERIFY(player.calibrationPosition());
            QVERIFY(player.beginCalibration(signal.playerFilter(2), 2000, calibrationVolume));
            QTRY_COMPARE(eof.size(), 1);
        }
        QFile dumped(directory.filePath("audiodump.wav"));
        QVERIFY(dumped.open(QIODevice::ReadOnly));
        const QByteArray data = dumped.readAll();
        const auto header = data.indexOf("data");
        QVERIFY(header > 0);
        const auto pcm = QByteArrayView(data).sliced(header + 8);
        QCOMPARE(qFromLittleEndian<qint32>(data.constData() + 24), rate);
        QVERIFY(pcm.size() >= qint64(signal.duration() * rate) * 4);
        std::vector<float> recording(pcm.size() / 4);
        for (qsizetype frame = 0; frame < qsizetype(recording.size()); ++frame) {
            const auto* sample = pcm.data() + frame * 4;
            const auto left = qFromLittleEndian<qint16>(sample);
            const auto right = qFromLittleEndian<qint16>(sample + 2);
            QCOMPARE(left, right);
            recording[frame] = left / 32768.f;
        }
        // Some system libmpv versions write an output buffer before the
        // pause lands. The exact seek leaves 22 seconds after that prefix.
        const auto prefix = double(recording.size()) / rate - 22;
        QVERIFY(prefix >= -0.001 && prefix < 2);
        double peak = 0;
        for (const double sample : recording)
            peak = qMax(peak, std::abs(sample));
        double expectedPeak = 0;
        for (int round = 0; round < signal.rounds(); ++round) {
            for (int frame = 0; frame < Signal::strikeSeconds * rate; ++frame)
                expectedPeak = qMax(expectedPeak, std::abs(signal.strike(double(frame) / rate, 0, round)));
        }
        QCOMPARE_LT(peak, 1.0);
        QCOMPARE_LT(std::abs(peak - expectedPeak * WebRemote::speakerVolumeGain(calibrationVolume)), 0.001);

        // The filter's formula and the guests' samples are the same sound.
        const double gain = WebRemote::speakerVolumeGain(calibrationVolume);
        for (int round = 0; round < signal.rounds(); ++round) {
            const auto start = qRound64((prefix + signal.slot(0, round)) * rate);
            double worst = 0;
            for (int frame = 0; frame < Signal::strikeSeconds * rate; ++frame)
                worst = qMax(worst, std::abs(recording[start + frame] - gain * signal.strike(double(frame) / rate, 0, round)));
            QCOMPARE_LT(worst, 0.01);
        }

        // So are the notes that wake the speakers, before the first round.
        const auto intro = signal.pcm(1, 0, 0, qint64(5.7 * rate));
        double worst = 0;
        double loudest = 0;
        for (qsizetype frame = 0; frame < intro.size() / 4; ++frame) {
            const double guest = qFromLittleEndian<qint16>(intro.constData() + frame * 4) / 32768.0;
            worst = qMax(worst, std::abs(recording[qRound64(prefix * rate) + frame] - gain * guest));
            loudest = qMax(loudest, std::abs(guest));
        }
        QCOMPARE_LT(worst, 0.01);
        QCOMPARE_GT(loudest, 0.05);

        const auto detection = signal.detect(recording, rate, prefix);
        const auto& arrivals = detection.arrivals;
        const auto host = Signal::measure(arrivals[0]);
        QCOMPARE(host.quality, Signal::Quality::Stable);
        QCOMPARE_LT(std::abs(host.delayMs), 0.5);
        QCOMPARE(Signal::measure(arrivals[1], &arrivals[0]).quality, Signal::Quality::NotHeard);
    }

    void theChordTakesThePlaceOfTheStrikes()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto cwd = QDir::currentPath();
        QVERIFY(QDir::setCurrent(directory.path()));
        const auto restore = qScopeGuard([&] { QDir::setCurrent(cwd); });
        using Signal = WebRemote::CalibrationSignal;
        const auto input = directory.filePath("source.wav");
        constexpr int rate = 48000;
        constexpr int seconds = 90;
        constexpr double at = 80;
        QVERIFY(writeFile(input, wave(QByteArray(seconds * rate * 4, '\0'), rate)));
        // Its strikes would sound through the chord.
        const Signal signal({ {}, {} }, 3);
        {
            Playback::AudioPlayer player(nullptr, "pcm");
            QVERIFY(!player.setCalibrationFilter(Signal::playerChordFilter(at)));
            QSignalSpy eof(&player, &Playback::AudioPlayer::endOfFile);
            player.play(input, "Chord test");
            player.pause();
            QTRY_VERIFY(player.calibrationPosition());
            QVERIFY(player.beginCalibration(signal.playerFilter(at - signal.slot(0, 0) - 0.1), 0, 100));
            QVERIFY(player.setCalibrationFilter(Signal::playerChordFilter(at)));
            QTRY_COMPARE_WITH_TIMEOUT(eof.size(), 1, 30000);
        }
        QFile dumped(directory.filePath("audiodump.wav"));
        QVERIFY(dumped.open(QIODevice::ReadOnly));
        const QByteArray data = dumped.readAll();
        const auto pcm = QByteArrayView(data).sliced(data.indexOf("data") + 8);
        const auto first = pcm.size() / 4 - qint64((seconds - at) * rate);
        double worst = 0;
        double peak = 0;
        for (int frame = -rate; frame < 5 * rate; ++frame) {
            const double heard = qFromLittleEndian<qint16>(pcm.data() + (first + frame) * 4) / 32768.0;
            worst = qMax(worst, std::abs(heard - Signal::chord(double(frame) / rate)));
            peak = qMax(peak, std::abs(heard));
        }
        QCOMPARE_LT(worst, 0.01);
        QCOMPARE_GT(peak, 0.2);
    }

    void compressedRequestsShareOneEncoding()
    {
        using Status = WebRemote::Speakers::SoundStatus;
        struct Reply {
            std::optional<Status> status;
            QByteArray bytes;
            int frames = 0;

            auto callback()
            {
                return [this](Status result, const QByteArray& body, int count) {
                    status = result;
                    bytes = body;
                    frames = count;
                };
            }
        };
        Reply first, second, cached, leaving, staying, destroyed;
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto& opus = WebRemote::soundFormat(WebRemote::SoundFormat::Opus);
        const auto path = directory.filePath("speaker.wav");
        QVERIFY(writeFile(path, wave(stereoPcm(4 * opus.chunk), PcmDecoder::sampleRate)));
        Playback::AudioPlayer player(nullptr, "null");
        player.setVolume(0);
        auto speakers = std::make_unique<WebRemote::Speakers>(player);
        speakers->setAllowed(true);
        const QJsonObject join { { "on", true }, { "formats", QJsonArray { "opus" } } };
        QVERIFY(speakers->configure("one", join, true));
        QVERIFY(speakers->configure("two", join, true));
        player.play(path, "Speaker chunks");
        QTRY_COMPARE(speakers->state("one").value("totalFrames").toInt(), 4 * opus.chunk);
        const auto handle = speakers->state("one").value("stream").toString();

        speakers->compressedSound("one", handle, 0, opus, first.callback());
        speakers->compressedSound("two", handle, 0, opus, second.callback());
        QVERIFY(!first.status && !second.status);
        QTRY_COMPARE(first.status, std::optional(Status::Ready));
        QCOMPARE(second.status, first.status);
        QCOMPARE(first.frames, opus.chunk);
        QCOMPARE(second.frames, first.frames);
        QVERIFY(!first.bytes.isEmpty());
        QCOMPARE(second.bytes, first.bytes);
        // Both replies share the allocation made by the encoder.
        QVERIFY(second.bytes.constData() == first.bytes.constData());
        speakers->compressedSound("one", handle, 0, opus, cached.callback());
        QCOMPARE(cached.status, first.status);
        QVERIFY(cached.bytes.constData() == first.bytes.constData());

        speakers->compressedSound("one", handle, opus.chunk, opus, leaving.callback());
        speakers->compressedSound("two", handle, opus.chunk, opus, staying.callback());
        speakers->leave("one");
        QCOMPARE(leaving.status, std::optional(Status::Left));
        QTRY_COMPARE(staying.status, std::optional(Status::Ready));
        QCOMPARE(staying.frames, opus.chunk);
        QCOMPARE(leaving.status, std::optional(Status::Left));

        speakers->compressedSound("two", handle, 2 * opus.chunk, opus, destroyed.callback());
        speakers.reset();
        QCOMPARE(destroyed.status, std::optional(Status::Gone));
    }

    void continuousOutputReloadsOnceAndKeepsAPausedPosition()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("continuous.wav");
        QVERIFY(writeFile(path, wave(stereoPcm(PcmDecoder::sampleRate * 4), PcmDecoder::sampleRate)));
        const auto output = qgetenv("CLOUDMUS_TEST_GUEST_AO");
        Playback::AudioPlayer player(nullptr, output.isEmpty() ? QByteArray("null") : output);
        player.setVolume(0);
        QSignalSpy resets(&player, &Playback::AudioPlayer::soundDiscontinuity);
        player.setContinuousOutput(true);
        QVERIFY(player.continuousOutput());
        QCOMPARE(resets.size(), 0);
        player.play(path, "Continuous output");
        QTRY_VERIFY(player.audiblePosition());

        resets.clear();
        player.setContinuousOutput(false);
        QCOMPARE(resets.size(), 1);
        QTRY_VERIFY(player.audiblePosition());
        resets.clear();
        player.setContinuousOutput(true);
        player.setContinuousOutput(true);
        QCOMPARE(resets.size(), 1);
        QTRY_VERIFY(player.audiblePosition());
        QTRY_VERIFY(player.audiblePosition().value_or(Playback::AudiblePosition { }).positionSeconds > 1.0);
        player.pause();
        QVERIFY(player.soundPaused());
        QVERIFY(!player.audiblePosition());
        const auto paused = player.calibrationPosition();
        QVERIFY(paused);
        resets.clear();
        player.setContinuousOutput(false);
        QCOMPARE(resets.size(), 1);
        QVERIFY(player.soundPaused());
        QVERIFY(!player.audiblePosition());
        QTRY_VERIFY(player.calibrationPosition());
        QCOMPARE(player.calibrationPosition()->positionMs, paused->positionMs);

        player.setContinuousOutput(true);
        QVERIFY(player.soundPaused());
        QTRY_VERIFY(player.calibrationPosition());
        QCOMPARE(player.calibrationPosition()->positionMs, paused->positionMs);
        player.resume();
        QTRY_VERIFY_WITH_TIMEOUT(player.audiblePosition().value_or(Playback::AudiblePosition { }).positionSeconds
                >= (paused->positionMs - 65) / 1000.0,
            650);
    }

    // It's a closed output that makes outputHasBeenContinuous() start over.
    void continuousOutputStaysOpenUntilSwitchedOff()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto file = [&](const char* name, double seconds) {
            const auto path = directory.filePath(name);
            return writeFile(path, wave(stereoPcm(int(PcmDecoder::sampleRate * seconds)), PcmDecoder::sampleRate))
                ? path
                : QString();
        };
        const auto lengthy = file("long.wav", 20);
        const auto brief = file("short.wav", 0.6);
        const auto next = file("next.wav", 0.8);
        QVERIFY(!lengthy.isEmpty() && !brief.isEmpty() && !next.isEmpty());

        const auto output = qgetenv("CLOUDMUS_TEST_GUEST_AO");
        Playback::AudioPlayer player(nullptr, output.isEmpty() ? QByteArray("null") : output);
        player.setVolume(0);
        QSignalSpy started(&player, &Playback::AudioPlayer::started);
        QSignalSpy ended(&player, &Playback::AudioPlayer::endOfFile);
        QSignalSpy failed(&player, &Playback::AudioPlayer::failed);
        QSignalSpy positions(&player, &Playback::AudioPlayer::positionChanged);
        const auto stayedOpen = [&] {
            QTest::qWait(400);
            return player.outputHasBeenContinuous();
        };

        // With nothing played yet, and none of it told as a track.
        player.setContinuousOutput(true);
        QTRY_VERIFY_WITH_TIMEOUT(player.outputHasBeenContinuous(), 5000);
        QVERIFY(started.isEmpty() && ended.isEmpty() && positions.isEmpty());
        QVERIFY(!player.loaded() && !player.audiblePosition());

        player.setStartPosition(5000);
        player.play(lengthy, "Long");
        QTRY_VERIFY(player.audiblePosition());
        // What the output still has queued counts as before the start.
        const double at = player.audiblePosition()->positionSeconds;
        QVERIFY2(at > 4.5 && at < 6, qPrintable(QString::number(at)));
        QCOMPARE(started.size(), 1);
        QVERIFY(stayedOpen());

        player.pause();
        QVERIFY(stayedOpen());
        player.stop();
        positions.clear();
        QVERIFY(stayedOpen());
        QVERIFY(positions.isEmpty());
        QVERIFY(!player.audiblePosition());

        // The start asked for was the other track's.
        player.play(lengthy, "Long");
        QTRY_VERIFY(player.audiblePosition());
        QVERIFY(player.audiblePosition()->positionSeconds < 2);
        QVERIFY(stayedOpen());

        // From one track to the prepared one, and on into the end of the queue.
        player.play(brief, "Short");
        QTRY_COMPARE(started.size(), 3);
        player.prepare(next, "Next");
        // At once, as the controller does.
        connect(&player, &Playback::AudioPlayer::endOfFile, this, [&player] { player.usePrepared(false); },
            Qt::SingleShotConnection);
        QTRY_COMPARE(ended.size(), 1);
        QTRY_COMPARE(started.size(), 4);
        QTRY_COMPARE(ended.size(), 2);
        QVERIFY(stayedOpen());
        QCOMPARE(started.size(), 4);
        QCOMPARE(ended.size(), 2);
        QVERIFY(!player.audiblePosition());

        // Changed by hand to the prepared one.
        player.play(lengthy, "Long");
        QTRY_COMPARE(started.size(), 5);
        player.prepare(next, "Next");
        player.usePrepared(true);
        QTRY_COMPARE(started.size(), 6);
        QTRY_COMPARE(ended.size(), 3);
        QVERIFY(stayedOpen());

        player.play(directory.filePath("missing.wav"), "Missing");
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(stayedOpen());
        QCOMPARE(started.size(), 6);

        // Nobody listens any more: the output is let go, also at the end of
        // a track that was playing then.
        player.setContinuousOutput(false);
        QTest::qWait(300);
        QVERIFY(!player.outputHasBeenContinuous());
        player.setContinuousOutput(true);
        player.play(brief, "Short");
        QTRY_COMPARE(started.size(), 7);
        player.setContinuousOutput(false);
        QTRY_COMPARE(ended.size(), 4);
        QTest::qWait(3300);
        QVERIFY(!player.outputHasBeenContinuous());
        player.play(brief, "Short");
        QTRY_COMPARE(started.size(), 8);
        QTRY_COMPARE(ended.size(), 5);
    }

    void readsThePlayerClockOnDemand()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("source.wav"));
        QVERIFY(writeFile(path, wave(stereoPcm(PcmDecoder::sampleRate * 3), PcmDecoder::sampleRate)));
        Playback::AudioPlayer player(nullptr, "null");
        player.setVolume(0);
        QVERIFY(!player.audiblePosition());
        player.play(path, QStringLiteral("PCM clock test"));
        QTRY_VERIFY(player.audiblePosition());
        const auto before = Playback::AudiblePosition::Clock::now();
        const auto first = player.audiblePosition();
        const auto after = Playback::AudiblePosition::Clock::now();
        QVERIFY(first);
        QVERIFY(first->time >= before);
        QVERIFY(first->time <= after);
        QTRY_VERIFY(player.audiblePosition().value_or(*first).positionSeconds > first->positionSeconds + 0.05);
    }
};

QObject* makePcmDecoderTest() { return new PcmDecoderTest; }

} // namespace Tests

#include "PcmDecoderTest.moc"
