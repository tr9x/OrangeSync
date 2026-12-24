// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include <QCoreApplication>
#include <QThread>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <QUuid>
#include <QWaitCondition>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QStringList>
#include <QTime>
#include <QStorageInfo>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QStandardPaths>
#include <QJsonArray>
#include <QJsonDocument>
#include <atomic>
#include <optional>
#include <thread>
#include <iostream>
#define private public
#include "syncengine.hpp"
#undef private
#include "i18n.hpp"
static int fails=0;
#define CHECK(c) do{ if(!(c)){ std::cout<<"FAIL line "<<__LINE__<<": "#c<<std::endl; ++fails;} }while(0)
void wr(const QString&p,const QByteArray&d,int mtimeOffsetSec=0){ QDir().mkpath(QFileInfo(p).absolutePath()); QFile f(p); f.open(QIODevice::WriteOnly); f.write(d); f.close();
 if(mtimeOffsetSec){ f.open(QIODevice::ReadWrite); f.setFileTime(QDateTime::currentDateTime().addSecs(mtimeOffsetSec),QFileDevice::FileModificationTime);} }
QByteArray rd(const QString&p){ QFile f(p); if(!f.open(QIODevice::ReadOnly)) return "<missing>"; return f.readAll(); }
static PlanStats gStats; static QList<PlanItem> gPlan;
SyncResult run(SyncProfile p,bool dry=false,bool force=false){ SyncWorker w; SyncResult r; QObject::connect(&w,&SyncWorker::finished,[&](const SyncResult&x){r=x;}); QObject::connect(&w,&SyncWorker::planReady,[&](const QUuid&,const QList<PlanItem>&pl,const PlanStats&st){gPlan=pl;gStats=st;}); w.execute(p,dry,false,force); return r; }
QStringList trashFiles(const QString&root){ QStringList out; QDirIterator it(root+"/.orangesync-trash",QDir::Files,QDirIterator::Subdirectories); while(it.hasNext()) out<<it.next(); return out; }
QByteArray trashContent(const QString&root,const QString&name){ for(auto&f:trashFiles(root)) if(f.endsWith("/"+name)) return rd(f); return "<none>"; }
int main(int c,char**v){ QCoreApplication a(c,v); QCoreApplication::setApplicationName("enginetest"); QStandardPaths::setTestModeEnabled(true); I18n::instance().setLanguage(I18n::Lang::EN);
 QTemporaryDir td; QString L=td.path()+"/L", R=td.path()+"/R"; QDir().mkpath(L); QDir().mkpath(R);
 SyncProfile p; p.name="t"; p.localPath=L; p.remotePath=R; p.minAgeSeconds=0; p.smbNameCheck=false;
 // ---- Update mode
 wr(L+"/a.txt","hello"); wr(L+"/sub/b.txt","world"); wr(L+"/.git/config","x"); wr(L+"/x.tmp","t"); wr(L+"/node_modules/m/i.js","j");
 p.mode=SyncMode::Update;
 auto dry=run(p,true); CHECK(dry.ok); CHECK(!QFile::exists(R+"/a.txt"));
 auto r=run(p); CHECK(r.ok); CHECK(rd(R+"/a.txt")=="hello"); CHECK(rd(R+"/sub/b.txt")=="world");
 CHECK(!QFile::exists(R+"/.git/config")); CHECK(!QFile::exists(R+"/x.tmp")); CHECK(!QFile::exists(R+"/node_modules"));
 CHECK(r.copied==2);
 // idempotent
 r=run(p); CHECK(r.ok); CHECK(r.copied==0&&r.updated==0);
 // update source newer
 wr(L+"/a.txt","hello2",+60); r=run(p); CHECK(r.updated==1); CHECK(rd(R+"/a.txt")=="hello2");
 // destination newer is kept in Update mode
 wr(R+"/a.txt","remote-edit",+300); r=run(p); CHECK(rd(R+"/a.txt")=="remote-edit");
 // update never deletes
 QFile::remove(L+"/sub/b.txt"); r=run(p); CHECK(QFile::exists(R+"/sub/b.txt")); CHECK(r.deleted==0);
 // ---- Mirror mode
 p.mode=SyncMode::Mirror; p.deleteExtraneous=true;
 r=run(p); CHECK(r.ok); CHECK(!QFile::exists(R+"/sub/b.txt")); CHECK(rd(R+"/a.txt")=="hello2"); CHECK(QDir(R+"/sub").exists()); wr(L+"/keep.txt","k"); wr(L+"/d/e.txt","e"); run(p); QDir(L+"/d").removeRecursively(); run(p); CHECK(!QDir(R+"/d").exists()); CHECK(QFile::exists(R+"/keep.txt"));
 // mirror safety: empty source must not wipe destination
 QDir(L).removeRecursively(); QDir().mkpath(L); r=run(p); CHECK(QFile::exists(R+"/a.txt"));
 // missing remote => unavailable, not an error flood
 SyncProfile q=p; q.remotePath=td.path()+"/nope"; auto ru=run(q); CHECK(!ru.ok); CHECK(ru.remoteUnavailable);
 // overlap guard
 SyncProfile o=p; o.remotePath=L+"/inner"; QDir().mkpath(L+"/inner"); auto ro=run(o); CHECK(!ro.ok);
 // ---- Two-way
 QDir(L).removeRecursively(); QDir(R).removeRecursively(); QDir().mkpath(L); QDir().mkpath(R);
 p.mode=SyncMode::TwoWay; p.conflict=ConflictPolicy::Newer;
 wr(L+"/l.txt","L1"); wr(R+"/r.txt","R1"); wr(L+"/both.txt","B0");
 r=run(p); CHECK(r.ok); CHECK(rd(R+"/l.txt")=="L1"); CHECK(rd(L+"/r.txt")=="R1"); CHECK(rd(R+"/both.txt")=="B0");
 // change on remote propagates to local
 wr(R+"/both.txt","B-remote",+120); r=run(p); CHECK(rd(L+"/both.txt")=="B-remote");
 // deletion on local propagates to remote
 QFile::remove(L+"/l.txt"); r=run(p); CHECK(!QFile::exists(R+"/l.txt")); CHECK(r.deleted==1);
 // conflict: both changed, newer wins
 wr(L+"/both.txt","local-new",+400); wr(R+"/both.txt","remote-old",+200); r=run(p);
 CHECK(rd(R+"/both.txt")=="local-new"); CHECK(rd(L+"/both.txt")=="local-new");
 // conflict KeepBoth
 p.conflict=ConflictPolicy::KeepBoth; wr(L+"/both.txt","LL",+900); wr(R+"/both.txt","RRR",+800); r=run(p);
 int conflictFiles=0; for(auto&f:QDir(L).entryList({"*.conflict-*"})) {(void)f;++conflictFiles;} CHECK(conflictFiles==1);
 CHECK(rd(L+"/both.txt")=="LL"); CHECK(rd(R+"/both.txt")=="LL");
 // bandwidth limit actually throttles (1 MB at 2 MB/s ~ >=0.4s)
 QDir(L).removeRecursively(); QDir(R).removeRecursively(); QDir().mkpath(L); QDir().mkpath(R);
 wr(L+"/big.bin",QByteArray(1024*1024,'x')); p.mode=SyncMode::Update; p.bandwidthMBps=2.0; r=run(p); CHECK(r.ok); CHECK(r.durationMs>=400); CHECK(rd(R+"/big.bin").size()==1024*1024);
 CHECK(!QFile::exists(R+"/big.bin.orangesync-part"));
 // ================= 1.0.1 safety tests =================
 auto fresh=[&]{ QDir(L).removeRecursively(); QDir(R).removeRecursively(); QDir().mkpath(L); QDir().mkpath(R); };
 SyncProfile s; s.name="s"; s.localPath=L; s.remotePath=R; s.mode=SyncMode::Mirror; s.minAgeSeconds=0; s.smbNameCheck=false; s.deleteGuardPercent=0;
 // trash: overwrite and delete keep the old versions
 fresh(); wr(L+"/doc.txt","v1"); run(s); wr(L+"/doc.txt","v2",+60); r=run(s);
 CHECK(rd(R+"/doc.txt")=="v2"); CHECK(trashContent(R,"doc.txt")=="v1");
 QFile::remove(L+"/doc.txt"); wr(L+"/keep.txt","k"); r=run(s);
 CHECK(!QFile::exists(R+"/doc.txt")); CHECK(trashFiles(R).size()==2);
 // the trash folder is never synchronized back / mirrored away
 CHECK(!QFile::exists(L+"/.orangesync-trash"));
 // trash disabled => permanent
 fresh(); s.useTrash=false; wr(L+"/a.txt","1"); run(s); wr(L+"/a.txt","22",+60); run(s); QFile::remove(L+"/a.txt"); wr(L+"/b.txt","b"); run(s);
 CHECK(!QDir(R+"/.orangesync-trash").exists()); s.useTrash=true;
 // retention purge: old batch removed, recent batch kept
 fresh(); wr(L+"/a.txt","1"); wr(R+"/.orangesync-trash/20200101-000000/old.txt","old");
 wr(R+"/.orangesync-trash/"+QDateTime::currentDateTime().addDays(-2).toString("yyyyMMdd-HHmmss")+"/recent.txt","recent");
 s.trashRetentionDays=30; r=run(s); CHECK(r.ok); CHECK(trashContent(R,"old.txt")=="<none>"); CHECK(trashContent(R,"recent.txt")=="recent");
 s.trashRetentionDays=0; wr(R+"/.orangesync-trash/20200101-000000/old.txt","old"); r=run(s); CHECK(trashContent(R,"old.txt")=="old"); s.trashRetentionDays=30;
 // mass-deletion guard
 fresh(); s.deleteGuardPercent=30; for(int i=0;i<20;++i) wr(L+QString("/f%1.txt").arg(i),"x"); run(s);
 for(int i=0;i<15;++i) QFile::remove(L+QString("/f%1.txt").arg(i));
 auto d=run(s,true); CHECK(d.ok); CHECK(gStats.guardTripped); CHECK(gStats.deleted==15); CHECK(QFile::exists(R+"/f0.txt"));
 r=run(s); CHECK(r.guardTripped); CHECK(!r.ok); CHECK(r.deleted==0); CHECK(QFile::exists(R+"/f0.txt"));
 r=run(s,false,true); CHECK(r.ok); CHECK(r.deleted==15); CHECK(!QFile::exists(R+"/f0.txt")); CHECK(QFile::exists(R+"/f19.txt"));
 // small trees are not guarded
 fresh(); for(int i=0;i<5;++i) wr(L+QString("/s%1.txt").arg(i),"x"); run(s); for(int i=0;i<4;++i) QFile::remove(L+QString("/s%1.txt").arg(i));
 r=run(s); CHECK(r.ok); CHECK(!r.guardTripped); CHECK(r.deleted==4);
 s.deleteGuardPercent=0;
 // SMB-incompatible names (logic + plan integration through filterSmbNames)
 { SyncWorker w; FsMap m; FsEntry f; f.size=1; f.mtime=1; FsEntry dd; dd.isDir=true;
   for(const char*n:{"ok.txt","bad:name.txt","trail.","CON.txt","Photo.JPG","photo.jpg","fine/inner.txt"}) m.insert(n,f);
   m.insert("dir?",dd); m.insert("dir?/child.txt",f); m.insert("fine",dd); m.insert("AUX",f);
   auto skips=w.filterSmbNames(m); QSet<QString> sk; for(auto&i:skips) sk.insert(i.rel);
   CHECK(sk.contains("bad:name.txt")); CHECK(sk.contains("trail.")); CHECK(sk.contains("CON.txt")); CHECK(sk.contains("AUX")); CHECK(sk.contains("dir?"));
   CHECK(!sk.contains("dir?/child.txt")); // children of a skipped folder are dropped silently
   CHECK(!m.contains("dir?/child.txt")); CHECK(m.contains("ok.txt")); CHECK(m.contains("fine/inner.txt"));
   CHECK(sk.size()==6); // 5 name problems + 1 case collision
   CHECK(m.contains("Photo.JPG")!=m.contains("photo.jpg")); // exactly one of the two survives
   CHECK(SyncWorker::smbNameProblem("normal name.txt").isEmpty()); CHECK(!SyncWorker::smbNameProblem("a|b").isEmpty());
   CHECK(!SyncWorker::smbNameProblem(QString(300,'x')).isEmpty()); CHECK(SyncWorker::smbNameProblem(".hidden").isEmpty()); }
 // fresh files are left for the next run
 fresh(); s.minAgeSeconds=10; wr(L+"/new.txt","n"); wr(L+"/old.txt","o",-120); r=run(s);
 CHECK(!QFile::exists(R+"/new.txt")); CHECK(rd(R+"/old.txt")=="o"); CHECK(r.skipped>=1);
 s.minAgeSeconds=0; r=run(s); CHECK(rd(R+"/new.txt")=="n");
 // source modified while it is being copied -> copy rejected, nothing half-written left behind
 fresh(); s.bandwidthMBps=0.5; wr(L+"/grow.bin",QByteArray(1024*1024,'g'),-120);
 std::thread mod([&]{ QThread::msleep(700); QFile f(L+"/grow.bin"); f.open(QIODevice::Append); f.write(QByteArray(4096,'+')); f.close(); });
 r=run(s); mod.join(); CHECK(r.errors==1); CHECK(!QFile::exists(R+"/grow.bin")); CHECK(!QFile::exists(R+"/grow.bin.orangesync-part"));
 s.bandwidthMBps=0.0; r=run(s); CHECK(r.ok); CHECK(QFileInfo(R+"/grow.bin").size()==1024*1024+4096);
 // not enough free space -> refused before anything is copied
 fresh(); { QFile big(L+"/huge.bin"); big.open(QIODevice::WriteOnly);
   if(big.resize(QStorageInfo(L).bytesAvailable()*2+(Q_INT64_C(1)<<30))) { big.close(); auto dr=run(s,true); CHECK(!gStats.spaceProblem.isEmpty()); wr(L+"/small.txt","s"); r=run(s); CHECK(!r.ok); CHECK(!r.remoteUnavailable); CHECK(!QFile::exists(R+"/small.txt")); }
   else std::cout<<"(skipped free-space test: filesystem refuses sparse 1 PiB file)"<<std::endl; }
 // ---- parallel transfers (1.0.3)
 { QTemporaryDir t2; QString PL=t2.path()+"/L", PR=t2.path()+"/R"; QDir().mkpath(PL); QDir().mkpath(PR);
   SyncProfile pp; pp.name="par"; pp.localPath=PL; pp.remotePath=PR; pp.minAgeSeconds=0; pp.smbNameCheck=false; pp.mode=SyncMode::Update; pp.parallelTransfers=8; pp.checksum=true;
   for(int i=0;i<400;++i) wr(PL+QString("/d%1/f%2.bin").arg(i%17).arg(i), QByteArray(1000+i*37, char('a'+i%26)));
   auto pr=run(pp); CHECK(pr.ok); CHECK(pr.copied==400); CHECK(pr.errors==0);
   int bad=0; for(int i=0;i<400;++i) if(rd(PR+QString("/d%1/f%2.bin").arg(i%17).arg(i))!=QByteArray(1000+i*37, char('a'+i%26))) ++bad; CHECK(bad==0);
   qint64 expectedBytes=0; for(int i=0;i<400;++i) expectedBytes+=1000+i*37; CHECK(pr.bytes==expectedBytes);
   QDirIterator leftovers(PR,QStringList()<<"*.orangesync-part",QDir::Files,QDirIterator::Subdirectories); CHECK(!leftovers.hasNext());
   pr=run(pp); CHECK(pr.copied==0&&pr.updated==0);
   // updates in parallel with trash
   for(int i=0;i<60;++i) wr(PL+QString("/d%1/f%2.bin").arg(i%17).arg(i), QByteArray(500, 'Z'), +100);
   pr=run(pp); CHECK(pr.ok); CHECK(pr.updated==60); CHECK(trashFiles(PR).size()==60);
   // bandwidth limit is shared between threads: 3 MB at 1.5 MB/s must take >= ~1.5 s even with 8 workers
   QTemporaryDir t3; QString BL=t3.path()+"/L", BR=t3.path()+"/R"; QDir().mkpath(BL); QDir().mkpath(BR);
   for(int i=0;i<6;++i) wr(BL+QString("/big%1.bin").arg(i), QByteArray(512*1024,'q'));
   SyncProfile bp=pp; bp.localPath=BL; bp.remotePath=BR; bp.checksum=false; bp.bandwidthMBps=1.5;
   QElapsedTimer tm; tm.start(); pr=run(bp); CHECK(pr.ok); CHECK(tm.elapsed()>=1400);
   // cancel in the middle of a batch leaves no partial files
   QTemporaryDir t4; QString CL=t4.path()+"/L", CR=t4.path()+"/R"; QDir().mkpath(CL); QDir().mkpath(CR);
   for(int i=0;i<12;++i) wr(CL+QString("/c%1.bin").arg(i), QByteArray(1024*1024,'c'));
   SyncProfile cp=pp; cp.localPath=CL; cp.remotePath=CR; cp.checksum=false; cp.bandwidthMBps=1.0;
   SyncWorker cw; SyncResult cres; QObject::connect(&cw,&SyncWorker::finished,[&](const SyncResult&x){cres=x;});
   std::thread canceller([&]{ QThread::msleep(800); cw.requestCancel(); });
   cw.execute(cp,false,false,false); canceller.join();
   CHECK(!cres.ok||cres.copied<12); QDirIterator part(CR,QStringList()<<"*.orangesync-part",QDir::Files,QDirIterator::Subdirectories); CHECK(!part.hasNext());
   // sequential mode (1 worker) still works
   pp.parallelTransfers=1; QDir(PR).removeRecursively(); QDir().mkpath(PR); pr=run(pp); CHECK(pr.copied==400);
 }
 // ---- rename detection (1.0.3)
 { QTemporaryDir t5; QString ML=t5.path()+"/L", MR=t5.path()+"/R"; QDir().mkpath(ML); QDir().mkpath(MR);
   SyncProfile mp; mp.name="mv"; mp.localPath=ML; mp.remotePath=MR; mp.minAgeSeconds=0; mp.smbNameCheck=false; mp.mode=SyncMode::Mirror; mp.deleteExtraneous=true; mp.useTrash=true; mp.deleteGuardPercent=0;
   QByteArray big(300*1024,'m'); QByteArray big2(300*1024,'n');
   wr(ML+"/old/video.bin",big,-600); wr(ML+"/old/other.bin",big2,-700); wr(ML+"/same1.bin",QByteArray(100*1024,'s'),-800);
   auto mr=run(mp); CHECK(mr.ok); CHECK(mr.copied==3);
   // move a folder's file: same size + mtime -> renamed on remote, nothing uploaded
   QDir().mkpath(ML+"/new"); QFile::rename(ML+"/old/video.bin",ML+"/new/video.bin");
   QFileInfo before(MR+"/old/video.bin"); qint64 inodeMtime=before.lastModified().toMSecsSinceEpoch();
   mr=run(mp); CHECK(mr.ok); CHECK(mr.copied==1); CHECK(mr.bytes==0); CHECK(rd(MR+"/new/video.bin")==big); CHECK(!QFile::exists(MR+"/old/video.bin"));
   CHECK(QFileInfo(MR+"/new/video.bin").lastModified().toMSecsSinceEpoch()==inodeMtime);
   CHECK(trashContent(MR,"video.bin")=="<none>"); // renamed, not trashed
   // ambiguous: two identical candidates -> plain copy + delete path, still correct
   QFile::copy(ML+"/same1.bin",ML+"/same2.bin"); { QFile f(ML+"/same2.bin"); f.open(QIODevice::ReadWrite); f.setFileTime(QFileInfo(ML+"/same1.bin").lastModified(),QFileDevice::FileModificationTime); }
   QFile::copy(ML+"/same1.bin",ML+"/same3.bin"); { QFile f(ML+"/same3.bin"); f.open(QIODevice::ReadWrite); f.setFileTime(QFileInfo(ML+"/same1.bin").lastModified(),QFileDevice::FileModificationTime); }
   run(mp); QFile::remove(ML+"/same1.bin"); mr=run(mp); CHECK(mr.ok); CHECK(!QFile::exists(MR+"/same1.bin")); CHECK(rd(MR+"/same2.bin").size()==100*1024);
   // different mtime -> not a rename (content may differ): copied and the old one deleted
   QFile::rename(ML+"/old/other.bin",ML+"/other-moved.bin"); wr(ML+"/other-moved.bin",big2,-10);
   mr=run(mp); CHECK(mr.ok); CHECK(mr.bytes==big2.size()); CHECK(rd(MR+"/other-moved.bin")==big2); CHECK(!QFile::exists(MR+"/old/other.bin"));
   // Update mode never renames/deletes
   SyncProfile up=mp; up.mode=SyncMode::Update; QFile::rename(ML+"/new/video.bin",ML+"/video-again.bin"); mr=run(up); CHECK(QFile::exists(MR+"/new/video.bin")); CHECK(QFile::exists(MR+"/video-again.bin"));
 }
 // ---- .syncignore + live bandwidth change (1.0.4)
 { QTemporaryDir t6; QString IL=t6.path()+"/L", IR=t6.path()+"/R"; QDir().mkpath(IL); QDir().mkpath(IR);
   SyncProfile ip; ip.name="ign"; ip.localPath=IL; ip.remotePath=IR; ip.minAgeSeconds=0; ip.smbNameCheck=false; ip.mode=SyncMode::Update;
   wr(IL+"/.syncignore","# generated stuff\nbuild/\n*.log\n"); wr(IL+"/keep.txt","k"); wr(IL+"/build/o.bin","b"); wr(IL+"/sub/run.log","l"); wr(IL+"/sub/ok.txt","o");
   auto ir=run(ip); CHECK(ir.ok); CHECK(QFile::exists(IR+"/keep.txt")); CHECK(QFile::exists(IR+"/sub/ok.txt")); CHECK(QFile::exists(IR+"/.syncignore"));
   CHECK(!QDir(IR+"/build").exists()); CHECK(!QFile::exists(IR+"/sub/run.log"));
   // the limit can be changed while a copy is running: start at 0.2 MB/s, lift the limit after 0.5 s
   QTemporaryDir t7; QString SL=t7.path()+"/L", SR=t7.path()+"/R"; QDir().mkpath(SL); QDir().mkpath(SR);
   wr(SL+"/slow.bin",QByteArray(3*1024*1024,'s'),-100);
   SyncProfile sp=ip; sp.localPath=SL; sp.remotePath=SR; sp.bandwidthMBps=0.2;
   SyncWorker w; SyncResult sres; QObject::connect(&w,&SyncWorker::finished,[&](const SyncResult&x){sres=x;});
   std::thread lift([&]{ QThread::msleep(500); w.setBandwidthLimit(0.0); });
   QElapsedTimer tm; tm.start(); w.execute(sp,false,false,false); lift.join();
   CHECK(sres.ok); CHECK(QFileInfo(SR+"/slow.bin").size()==3*1024*1024); CHECK(tm.elapsed()<6000); // 3 MB at 0.2 MB/s would need ~15 s
 }
 // ---- the folder itself is copied, not only its contents (2.0.3)
 { QTemporaryDir t8; const QString FL=t8.path()+"/Zdjecia", FR=t8.path()+"/share"; QDir().mkpath(FL); QDir().mkpath(FR);
   wr(FL+"/a.jpg","a"); wr(FL+"/sub/b.jpg","b"); wr(FR+"/foreign.txt","keep me");
   SyncProfile fp; fp.name="inc"; fp.localPath=FL; fp.remotePath=FR; fp.includeFolder=true; fp.minAgeSeconds=0; fp.smbNameCheck=false; fp.mode=SyncMode::Mirror;
   CHECK(fp.resolvedRemotePath()==FR+"/Zdjecia"); CHECK(fp.remoteDisplay()==FR+"/Zdjecia");
   CHECK(SyncProfile::fromJson(fp.toJson()).includeFolder); CHECK(!SyncProfile::fromJson(QJsonObject{}).includeFolder);
   auto fr=run(fp,true); CHECK(fr.ok); CHECK(gStats.newFiles==2); CHECK(!QDir(FR+"/Zdjecia").exists()); // a preview creates nothing
   fr=run(fp); CHECK(fr.ok); CHECK(rd(FR+"/Zdjecia/a.jpg")=="a"); CHECK(rd(FR+"/Zdjecia/sub/b.jpg")=="b");
   CHECK(!QFile::exists(FR+"/a.jpg")); CHECK(rd(FR+"/foreign.txt")=="keep me"); // mirror stays inside its folder
   // a missing destination is still reported, not created
   SyncProfile gone=fp; gone.remotePath=t8.path()+"/nope"; fr=run(gone); CHECK(!fr.ok); CHECK(fr.remoteUnavailable); CHECK(!QDir(gone.remotePath).exists());
   // two-way: switching the option on must not treat the old state as "deleted on the server"
   QDir(FR).removeRecursively(); QDir().mkpath(FR); fp.mode=SyncMode::TwoWay; fp.includeFolder=false;
   fr=run(fp); CHECK(fr.ok); CHECK(QFile::exists(FR+"/a.jpg"));
   wr(FR+"/Zdjecia/other.jpg","o"); fp.includeFolder=true; fr=run(fp); CHECK(fr.ok); CHECK(fr.deleted==0);
   CHECK(rd(FL+"/a.jpg")=="a"); CHECK(rd(FL+"/sub/b.jpg")=="b"); CHECK(rd(FR+"/Zdjecia/a.jpg")=="a"); CHECK(rd(FL+"/other.jpg")=="o");
   // and afterwards deletions travel as usual
   QFile::remove(FL+"/a.jpg"); fr=run(fp); CHECK(fr.ok); CHECK(fr.deleted==1); CHECK(!QFile::exists(FR+"/Zdjecia/a.jpg"));
 }
 std::cout<<(fails?"FAILED":"ALL ENGINE TESTS PASSED")<<" ("<<fails<<" failures)"<<std::endl; return fails?1:0; }
