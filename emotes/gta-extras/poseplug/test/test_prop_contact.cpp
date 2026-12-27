#include "../src/pose_core.hpp"
#include <fstream>
#include <cstdlib>
using namespace vip;

int main(int argc,char** argv)
{
    if(argc!=3)return 2;
    const std::string file=argv[1];Clip clip;std::string error;
    if(!clip.load(std::wstring(file.begin(),file.end()).c_str(),error)) {
        std::fprintf(stderr,"%s\n",error.c_str());return 1;
    }
    if(clip.prop_contact.size()!=clip.frames)return 3;
    std::ifstream input(argv[2]);int count=0;input>>count;if(count<1||count>4096)return 4;
    Skeleton base;base.parent.resize(count);base.bind_rot.resize(count);base.bind_pos.resize(count);
    std::vector<uint32_t> tags(count);
    for(int i=0;i<count;++i) {
        auto& q=base.bind_rot[i];auto& p=base.bind_pos[i];
        input>>tags[i]>>base.parent[i]>>q.x>>q.y>>q.z>>q.w>>p.x>>p.y>>p.z;
    }
    if(!input)return 5;
    base.entry_bone.assign(clip.entries.size(),-1);
    for(size_t e=0;e<clip.entries.size();++e)for(int i=0;i<count;++i)
        if(tags[i]&&(tags[i]==clip.entries[e].tag||tags[i]==clip.entries[e].alt_tag))base.entry_bone[e]=i;
    unsigned checked=0;float worst=0;
    for(float proportion : {.85f,1.0f,1.2f}) {
        Skeleton skeleton=base;for(auto& p:skeleton.bind_pos)p=p*proportion;
        Retarget target;if(!target.prepare(clip,skeleton))return 6;
        target.configure_grounding(clip,skeleton,{0},skeleton.bind_rot,skeleton.bind_pos);
        const float floor=-1.02f*proportion;
        for(uint32_t frame=0;frame<clip.frames+300;++frame) {
            const float t=static_cast<float>(frame)/clip.fps;
            std::vector<Q> q,plain_q;std::vector<V3> p,plain_p;
            target.evaluate(clip,skeleton,t,plain_q,plain_p);
            target.evaluate(clip,skeleton,t,q,p,nullptr,nullptr,nullptr,nullptr,floor);
            if(q.size()!=plain_q.size())return 7;
            for(size_t i=0;i<q.size();++i)if(std::memcmp(&q[i],&plain_q[i],sizeof(Q)))return 8;
            auto local_q=skeleton.bind_rot;auto local_p=skeleton.bind_pos;
            for(size_t i=0;i<target.write.size();++i)local_q[target.write[i]]=q[i];
            for(size_t i=0;i<target.pos_bones.size();++i)local_p[target.pos_bones[i]]=p[i];
            std::vector<Q> world_q(count);std::vector<V3> world_p(count);
            for(int i=0;i<count;++i) {
                const int parent=skeleton.parent[i];
                world_q[i]=parent<0?local_q[i]:mul(world_q[parent],local_q[i]);
                world_p[i]=parent<0?local_p[i]:world_p[parent]+rotate(world_q[parent],local_p[i]);
            }
            const V3 source=clip.sample_prop_contact(t);
            const float desired=floor+source.x+source.y*target.scale;
            const float difference=std::fabs(dot(world_p[target.pelvis],target.up_axis)-desired);
            worst=std::fmax(worst,difference);
            if(difference>.00002f) {
                std::fprintf(stderr,"contact failure scale=%.2f frame=%u error=%.7f\n",proportion,frame,difference);return 9;
            }
            ++checked;
        }
    }
    std::printf("PASS %u source seat/pose samples on three rig proportions; worst error %.8f m; all rotations unchanged\n",checked,worst);
    return 0;
}
