#include "network/cluster.hpp"
#include "network/socket.hpp"
#include "utility/multithreading.hpp"
#include "utility/sceneparser.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <csignal>
#include <deque>
#include <iostream>
#include <mutex>
#include <thread>

using namespace RayTracer;

static constexpr std::uint32_t MAGIC = 0x52544331;      // "RTC1"
static constexpr std::uint32_t END_OF_WORK = 0xFFFFFFFF;
static constexpr std::uint32_t MAX_SCENE_SIZE = 16 * 1024 * 1024;
static constexpr int CONNECT_TIMEOUT = 3;
static constexpr int BLOCK_TIMEOUT = 120;

static unsigned char toByte(double value)
{
    return static_cast<unsigned char>(std::clamp(std::lround(value), 0L, 255L));
}

namespace {
    // Blocks of rows still to render, shared by the local threads and the network threads.
    class BlockQueue {
        private:
            std::mutex mutex;
            std::deque<int> blocks;
        public:
            explicit BlockQueue(int count)
            {
                for (int i = 0; i < count; ++i)
                    blocks.push_back(i);
            }
            int pop()
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (blocks.empty())
                    return -1;
                int b = blocks.front();
                blocks.pop_front();
                return b;
            }
            void giveBack(int block)
            {
                std::lock_guard<std::mutex> lock(mutex);
                blocks.push_front(block);
            }
    };

    struct Job {
        const Scene &scene;
        const Camera &camera;
        const RenderSettings &settings;
        const std::string &sceneText;
        const std::string &sceneName;
        BlockQueue &queue;
        std::vector<Math::Vector3D> &pixels;
        std::vector<std::atomic<bool>> &done;
    };
}

static void blockRange(const RenderSettings &settings, int block, int &firstRow, int &rowCount)
{
    firstRow = block * Cluster::ROWS_PER_BLOCK;
    rowCount = std::min(Cluster::ROWS_PER_BLOCK, settings.height - firstRow);
}

static void storeBlock(Job &job, int block, int firstRow, const std::vector<Math::Vector3D> &rows)
{
    std::copy(rows.begin(), rows.end(), job.pixels.begin() + static_cast<std::ptrdiff_t>(firstRow) * job.settings.width);
    job.done[block] = true;
}

static void localThread(Job &job)
{
    for (int block = job.queue.pop(); block >= 0; block = job.queue.pop()) {
        int firstRow, rowCount;
        blockRange(job.settings, block, firstRow, rowCount);
        storeBlock(job, block, firstRow, renderRows(job.scene, job.camera, job.settings, firstRow, rowCount, 1));
    }
}

static void remoteThread(Job &job, const std::string &host, int port, int &blocksDone)
{
    std::string name = host + ":" + std::to_string(port);
    std::string error;
    Socket sock = Socket::connectTo(host, port, CONNECT_TIMEOUT, error);
    if (!sock.isValid()) {
        std::cerr << "Warning: cluster worker " << name << " unreachable (" << error << "), rendering without it\n";
        return;
    }
    sock.setReceiveTimeout(BLOCK_TIMEOUT);
    std::uint32_t status = 0, width = 0, height = 0;
    if (!sock.sendU32(MAGIC) || !sock.sendString(job.sceneName) || !sock.sendString(job.sceneText)
        || !sock.recvU32(status)) {
        std::cerr << "Warning: cluster worker " << name << " did not answer\n";
        return;
    }
    if (status != 1) {
        std::string message;
        sock.recvString(message, 4096);
        std::cerr << "Warning: cluster worker " << name << " refused the scene: " << message << "\n";
        return;
    }
    if (!sock.recvU32(width) || !sock.recvU32(height)
        || width != static_cast<std::uint32_t>(job.settings.width)
        || height != static_cast<std::uint32_t>(job.settings.height)) {
        std::cerr << "Warning: cluster worker " << name << " parsed a different image size\n";
        return;
    }

    std::vector<unsigned char> bytes;
    for (int block = job.queue.pop(); block >= 0; block = job.queue.pop()) {
        int firstRow, rowCount;
        blockRange(job.settings, block, firstRow, rowCount);
        std::size_t expected = static_cast<std::size_t>(rowCount) * job.settings.width * 3;
        std::uint32_t size = 0;
        bytes.resize(expected);
        if (!sock.sendU32(static_cast<std::uint32_t>(firstRow)) || !sock.sendU32(static_cast<std::uint32_t>(rowCount))
            || !sock.recvU32(size) || size != expected || !sock.recvAll(bytes.data(), expected)) {
            // The block goes back to the queue: another worker or the master renders it.
            job.queue.giveBack(block);
            std::cerr << "Warning: cluster worker " << name << " lost, its work is redistributed\n";
            return;
        }
        std::vector<Math::Vector3D> rows(static_cast<std::size_t>(rowCount) * job.settings.width);
        for (std::size_t i = 0; i < rows.size(); ++i)
            rows[i] = Math::Vector3D(bytes[i * 3], bytes[i * 3 + 1], bytes[i * 3 + 2]);
        storeBlock(job, block, firstRow, rows);
        ++blocksDone;
    }
    sock.sendU32(END_OF_WORK);
}

std::vector<Math::Vector3D> Cluster::render(const Scene &scene, const Camera &camera,
    const RenderSettings &settings, const std::string &sceneText, const std::string &sceneName)
{
    int blockCount = (settings.height + ROWS_PER_BLOCK - 1) / ROWS_PER_BLOCK;
    std::vector<Math::Vector3D> pixels(static_cast<std::size_t>(settings.width) * settings.height);
    std::vector<std::atomic<bool>> done(static_cast<std::size_t>(blockCount));
    for (auto &d : done)
        d = false;
    BlockQueue queue(blockCount);
    Job job{scene, camera, settings, sceneText, sceneName, queue, pixels, done};

    std::vector<int> remoteBlocks(settings.workers.size(), 0);
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < settings.workers.size(); ++i)
        threads.emplace_back(remoteThread, std::ref(job), settings.workers[i].first,
            settings.workers[i].second, std::ref(remoteBlocks[i]));
    for (unsigned int i = 0; i < localThreadCount(); ++i)
        threads.emplace_back(localThread, std::ref(job));
    for (auto &t : threads)
        t.join();

    // Safety net: a block given back after the local threads finished is rendered now.
    int leftovers = 0;
    for (int block = 0; block < blockCount; ++block) {
        if (done[block])
            continue;
        int firstRow, rowCount;
        blockRange(settings, block, firstRow, rowCount);
        storeBlock(job, block, firstRow, renderRows(scene, camera, settings, firstRow, rowCount, localThreadCount()));
        ++leftovers;
    }
    int remoteTotal = 0;
    for (std::size_t i = 0; i < settings.workers.size(); ++i) {
        std::cout << "Cluster: " << settings.workers[i].first << ":" << settings.workers[i].second
                  << " rendered " << remoteBlocks[i] << "/" << blockCount << " blocks\n";
        remoteTotal += remoteBlocks[i];
    }
    std::cout << "Cluster: master rendered " << (blockCount - remoteTotal) << "/" << blockCount << " blocks";
    if (leftovers > 0)
        std::cout << " (" << leftovers << " recovered after a worker failure)";
    std::cout << "\n";
    return pixels;
}

static void serveMaster(Socket &client)
{
    std::uint32_t magic = 0;
    std::string sceneName, sceneText;
    if (!client.recvU32(magic) || magic != MAGIC || !client.recvString(sceneName, 4096)
        || !client.recvString(sceneText, MAX_SCENE_SIZE)) {
        std::cerr << "Worker: invalid request, connection closed\n";
        return;
    }
    Scene scene;
    Camera camera;
    RenderSettings settings;
    settings.ignoreCluster = true;
    if (!SceneParser::loadSceneFromString(sceneText, sceneName, scene, camera, settings)) {
        client.sendU32(0);
        client.sendString("the scene could not be loaded on the worker (see its error output)");
        return;
    }
    if (!client.sendU32(1) || !client.sendU32(static_cast<std::uint32_t>(settings.width))
        || !client.sendU32(static_cast<std::uint32_t>(settings.height)))
        return;
    std::cout << "Worker: rendering '" << sceneName << "' (" << settings.width << "x" << settings.height << ")" << std::endl;

    int blocks = 0;
    std::vector<unsigned char> bytes;
    while (true) {
        std::uint32_t firstRow = 0, rowCount = 0;
        if (!client.recvU32(firstRow) || firstRow == END_OF_WORK || !client.recvU32(rowCount))
            break;
        if (rowCount == 0 || firstRow >= static_cast<std::uint32_t>(settings.height)
            || rowCount > static_cast<std::uint32_t>(settings.height) - firstRow)
            break;
        std::vector<Math::Vector3D> rows = renderRows(scene, camera, settings, static_cast<int>(firstRow),
            static_cast<int>(rowCount), localThreadCount());
        bytes.resize(rows.size() * 3);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            bytes[i * 3] = toByte(rows[i].x);
            bytes[i * 3 + 1] = toByte(rows[i].y);
            bytes[i * 3 + 2] = toByte(rows[i].z);
        }
        if (!client.sendU32(static_cast<std::uint32_t>(bytes.size())) || !client.sendAll(bytes.data(), bytes.size()))
            break;
        ++blocks;
    }
    std::cout << "Worker: done, " << blocks << " blocks rendered" << std::endl;
}

int Cluster::runWorker(int port)
{
    std::signal(SIGPIPE, SIG_IGN);
    std::string error;
    Socket server = Socket::listenOn(port, error);
    if (!server.isValid()) {
        std::cerr << "Error: cannot listen on port " << port << ": " << error << "\n";
        return 84;
    }
    std::cout << "Worker listening on port " << port << " (Ctrl+C to stop)" << std::endl;
    while (true) {
        Socket client = server.accept();
        if (!client.isValid())
            continue;
        try {
            serveMaster(client);
        } catch (const std::exception &e) {
            std::cerr << "Worker: " << e.what() << "\n";
        }
    }
}
