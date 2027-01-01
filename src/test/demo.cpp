#include "test.h"
#include <gtest/gtest.h>

#include <engine/shared/demo.h>
#include <engine/shared/network.h>
#include <engine/shared/snapshot.h>
#include <engine/storage.h>

#include <memory>
#include <utility>
#include <vector>

namespace
{
int MakeSnapshot(CSnapshotBuilder &Builder, char *pData, int Value)
{
	Builder.Init();
	int *pValue = static_cast<int *>(Builder.NewItem(1, 0, sizeof(int)));
	*pValue = Value;
	return Builder.Finish(pData);
}

class CMessageCollector : public CDemoPlayer::IListener
{
public:
	void OnDemoPlayerSnapshot(void *pData, int Size) override
	{
		const CSnapshot *pSnapshot = static_cast<CSnapshot *>(pData);
		ASSERT_TRUE(pSnapshot->IsValid(Size));
		ASSERT_EQ(pSnapshot->NumItems(), 1);
		const int *pValue = static_cast<const int *>(pSnapshot->FindItem(1, 0));
		ASSERT_NE(pValue, nullptr);
		m_Snapshots.push_back({m_pPlayer->Info()->m_Info.m_CurrentTick, *pValue});
	}

	void OnDemoPlayerMessage(void *pData, int Size) override
	{
		ASSERT_EQ(Size, static_cast<int>(sizeof(int)));
		m_vMessages.push_back(*static_cast<int *>(pData));
	}

	CDemoPlayer *m_pPlayer = nullptr;
	std::vector<int> m_vMessages;
	std::vector<std::pair<int, int>> m_Snapshots;
};
}

TEST(DemoSlice, PreservesInitialStateMessages)
{
	CNetBase::Init();
	CTestInfo Info;
	Info.m_DeleteTestStorageFilesOnSuccess = true;
	std::unique_ptr<IStorage> pStorage(Info.CreateTestStorage());
	ASSERT_NE(pStorage, nullptr);

	CSnapshotDelta SnapshotDelta;
	SnapshotDelta.SetStaticsize(1, sizeof(int));
	unsigned char aMapData[4] = {1, 2, 3, 4};
	{
		CDemoRecorder Recorder(&SnapshotDelta);
		ASSERT_EQ(Recorder.Start(pStorage.get(), nullptr, "source.demo", "test", "map", SHA256_ZEROED, 0, "server", sizeof(aMapData), aMapData), 0);

		const int Capabilities = 100;
		const int TickZeroMessage = 101;
		const int SelectedMessage = 102;
		const int TickOneMessage = 103;
		// Late recorder starts inject capabilities before the first tick marker.
		// These are the only messages that belong to the demo's initial state.
		Recorder.RecordMessage(&Capabilities, sizeof(Capabilities));
		for(int Tick = 0; Tick <= 3; ++Tick)
		{
			CSnapshotBuilder Builder;
			char aSnapshot[CSnapshot::MAX_SIZE];
			const int SnapshotSize = MakeSnapshot(Builder, aSnapshot, Tick);
			ASSERT_GT(SnapshotSize, 0);
			Recorder.RecordSnapshot(Tick, aSnapshot, SnapshotSize);
			if(Tick == 0)
				Recorder.RecordMessage(&TickZeroMessage, sizeof(TickZeroMessage));
			if(Tick == 1)
				Recorder.RecordMessage(&TickOneMessage, sizeof(TickOneMessage));
			if(Tick == 2)
				Recorder.RecordMessage(&SelectedMessage, sizeof(SelectedMessage));
		}
		Recorder.Stop();
	}

	CDemoPlayer SourcePlayer(&SnapshotDelta, false);
	ASSERT_EQ(SourcePlayer.Load(pStorage.get(), nullptr, "source.demo", IStorage::TYPE_ALL), 0);
	CMessageCollector SourceCollector;
	SourceCollector.m_pPlayer = &SourcePlayer;
	SourcePlayer.SetListener(&SourceCollector);
	SourcePlayer.Play();
	while(SourcePlayer.IsPlaying())
	{
		const CDemoPlayer::CPlaybackInfo *pInfo = SourcePlayer.Info();
		SourcePlayer.Update(false);
		if(pInfo->m_Info.m_Paused)
			break;
	}
	SourcePlayer.Stop();
	EXPECT_EQ(SourceCollector.m_vMessages.size(), 4);
	EXPECT_EQ(SourceCollector.m_Snapshots.size(), 4);

	CDemoEditor Editor;
	Editor.Init("test", &SnapshotDelta, nullptr, pStorage.get());
	Editor.Slice("source.demo", "slice.demo", 1, 2, nullptr, nullptr);

	CDemoPlayer Player(&SnapshotDelta, false);
	ASSERT_EQ(Player.Load(pStorage.get(), nullptr, "slice.demo", IStorage::TYPE_ALL), 0);
	CMessageCollector Collector;
	Collector.m_pPlayer = &Player;
	Player.SetListener(&Collector);
	Player.Play();
	while(Player.IsPlaying())
	{
		const CDemoPlayer::CPlaybackInfo *pInfo = Player.Info();
		Player.Update(false);
		if(pInfo->m_Info.m_Paused)
			break;
	}
	Player.Stop();

	EXPECT_EQ(Collector.m_vMessages, (std::vector<int>{100, 101, 103, 102}));
	ASSERT_EQ(Collector.m_Snapshots.size(), 2);
	EXPECT_EQ(Collector.m_Snapshots[0], (std::pair<int, int>{1, 1}));
	EXPECT_EQ(Collector.m_Snapshots[1], (std::pair<int, int>{2, 2}));
}
