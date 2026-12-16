// Offline D3D11 reference for close views. All coordinates in Blender metres.
struct Projection {
    float4 right;
    float4 up;
    float4 depth;
};
cbuffer Views : register(b0) {
    Projection views[18];  // camera, sunlight, 16 sky samples
    float4 settings;       // light span, sky span, flat palette switch, ground mode (1 farm, 2 estate, 3 bank, 4-6 posad, 7-10 crossing, 11-14 regional, 15-19 town, 20-24 industry, 25-30 farms, 31 overview)
};
cbuffer PassIndex : register(b1) {
    uint viewIndex;
};
Texture2D<float> sunDepth : register(t0);
Texture2D<float> skyDepth : register(t1);

struct Input {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD;
    float4 tint : COLOR;
};
struct Vertex {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 tint : COLOR;
};

float3 project(float3 p, uint i) {
    float4 v = float4(p, 1);
    return float3(dot(v, views[i].right), dot(v, views[i].up), dot(v, views[i].depth));
}

Vertex vertex(Input v) {
    Vertex o;
    o.pos = float4(project(v.pos, viewIndex), 1);
    o.world = v.pos;
    o.normal = v.normal;
    o.uv = v.uv;
    o.tint = v.tint;
    return o;
}

float depthOnly(Vertex v) : SV_Target {
    return v.pos.z;
}

float hash(float2 p) {
    float3 q = frac(p.xyx * float3(.1031, .1030, .0973));
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

float noise(float2 p) {
    float2 ip = floor(p);
    float2 t = frac(p);
    t = t*t*(3-2*t);
    return lerp(lerp(hash(ip), hash(ip+float2(1,0)), t.x),
                lerp(hash(ip+float2(0,1)), hash(ip+1), t.x), t.y);
}

float fibres(float2 uv) {
    float2 p = uv * float2(2.4, 45);
    p.y += 1.4*noise(uv*float2(.85, 5)) + .48*noise(uv*float2(2, 9));
    return .44*noise(p) + .28*noise(p*2.15) + .18*noise(p*4.5) + .10*noise(p*8.6);
}

float visibility(float3 p, float3 n) {
    float3 q = project(p + n*settings.x*.0009, 1);
    float2 tc = q.xy * float2(.5,-.5)+.5;
    if (any(tc < .005) || any(tc > .995)) return 1;
    float sum = 0;
    float sz = 1.5;
    [unroll] for (int k = 0; k < 32; ++k) {
        float a = k*2.399963;
        float2 delta = float2(cos(a),sin(a))*sqrt((k+.5)/32.0);
        float z = sunDepth.Load(int3(tc*2048 + delta*sz,0));
        float distance = (q.z - z)*settings.x*2;
        sum += distance < settings.x*.00072 ? 1 : 0;
        if (k == 0) sz = clamp(distance*8, 1.5, 16);
    }
    return sum/32;
}

float skylight(float3 p, float3 n) {
    float total = 0, visible = 0;
    [unroll] for (uint j = 0; j < 16; ++j) {
        uint i = j+2;
        float w = saturate(dot(n, -normalize(views[i].depth.xyz)));
        float3 q = project(p + n*settings.y*.002, i);
        float2 tc = q.xy*float2(.5,-.5)+.5;
        int2 tile = int2(j%4,j/4);
        float z = skyDepth.Load(int3(tile*512+clamp(int2(tc*512),0,511),0));
        float gap = (q.z-z)*2*settings.y;
        float open = gap < settings.y*.0011 || any(tc<=0) || any(tc>=1) ? 1 : 0;
        total += w;
        visible += open*w;
    }
    return (visible+.25)/(total+.25);
}

float pathDistance(float2 p, float2 a, float2 b) {
    float2 v = b-a;
    return length(p-a-v*saturate(dot(p-a,v)/dot(v,v)));
}

// Surface wear follows the paths from the gate to the three buildings.
float3 yardGround(float2 p, bool winter) {
    float broad = noise(p*.48);
    float detail = noise(p*4)*.5 + noise(p*11)*.3 + noise(p*44)*.2;
    float2 q = p + .39*(float2(broad,noise(p*.7))-.5);
    float2 fork = float2(2.35,-3.6);
    float d = min(pathDistance(q,float2(3.2,-85),fork)*.72,
                  pathDistance(q,fork,float2(-5.1,-2)));
    d = min(d, pathDistance(q, fork, float2(5.78,-.31)));
    d = min(d, pathDistance(q, float2(-4.75,-2.62),float2(-7.3,-1.7))*1.28);
    float edge = smoothstep(.33,1.37,d+(detail-.5)*1.6);
    float3 dirt = float3(.42,.34,.25)*(.59+.75*detail);
    float3 grass = lerp(float3(.24,.26,.155),float3(.39,.37,.22),broad);
    grass *= .54 + .92*detail;
    if (winter) return lerp(float3(.56,.55,.49),float3(.88,.92,.95),edge)*(.88+.21*detail);
    return lerp(dirt,grass,edge);
}

float3 estateGround(float2 p, bool winter) {
    float grain = noise(p*4)*.5 + noise(p*11)*.3 + noise(p*35)*.2;
    float damp = noise(p*.22);
    float d = min(pathDistance(p,float2(0,-95),float2(0,-1.7))*.65,
                  pathDistance(p,float2(-8,-3.4),float2(10,-3.4)));
    if (settings.w > 5.5) {
        d = min(pathDistance(p,float2(-85,-5.7),float2(85,-5.7))*.62,
                pathDistance(float2(abs(p.x),p.y),float2(5,-6),float2(5,-1))*.72);
        d = min(d, pathDistance(p,float2(-8,-1.7),float2(8,-1.7)));
    } else if (settings.w > 4.5) {
        d = min(pathDistance(p,float2(0,-95),float2(0,2))*.73,
                pathDistance(p,float2(-4,-2.7),float2(6.6,-2.3)));
    } else if (settings.w > 3.5) {
        d = min(pathDistance(p,float2(0,-95),float2(0,1.9))*.54,
                pathDistance(float2(abs(p.x),p.y),float2(4,-6),float2(4,2))*.72);
        d = min(d, pathDistance(p,float2(-4,1),float2(4,1)));
        d = min(d, pathDistance(p,float2(-4,-6),float2(4,-6)));
    }
    float path = smoothstep(.5, 1.65, d+(grain-.5)*1.3+(damp-.5)*.8);
    float3 turf = lerp(float3(.21,.26,.13),float3(.39,.405,.21),damp);
    if (winter) return lerp(float3(.58,.55,.49),float3(.88,.92,.95),path)*(.85+.26*grain);
    return lerp(float3(.44,.36,.27),turf,path)*(.55+.91*grain);
}

float4 surface(Vertex v) : SV_Target {
    float3 n = normalize(v.normal);
    float3 eye = -normalize(views[0].depth.xyz);
    if (dot(n,eye) < 0) n = -n;
    float3 p = v.world;
    float3 sun = -normalize(views[1].depth.xyz);
    float2 uv = v.uv;
    uint kind = (uint)round(v.tint.a);
    float3 base = v.tint.rgb;
    float cloud = noise(p.xy*.53 + p.z*.32)*.65 + noise(p.xz*1.6+p.y*.63)*.35;
    float grain = fibres(uv);
    float glint = .015;
    if (kind == 0) {
        base *= clamp(.96 + (grain-.5)*1.12 + (cloud-.5)*.45, .35, 1.45);
    } else if (kind == 1) {
        float rings = sin(170*length(uv*.74)+noise(uv*4)*4);
        base *= .93 + .14*noise(uv*36) + .055*rings;
    } else if (kind == 2) {
        base *= .78 + .23*noise(uv*17) + .16*cloud;
    } else if (kind == 3) {
        glint = .32;
        base *= float3(.82,1,1.1);
    } else if (kind == 4) {
        glint = .55;
    } else if (kind == 5) {
        base *= .92 + .16*noise(uv*.36) + .045*(noise(uv*16)-.5);
    } else if (kind == 6) {
        base *= .97 + .05*noise(uv*12);
    } else {
        base *= .86 + .21*noise(uv*float2(2,8)) + .09*noise(uv*float2(5,34));
        glint = .09;
    }
    if (kind >= 8) {
        float2 v2 = float2(p.x+p.z*.61,p.y-p.z*.47);
        float fine = noise(v2*19)*.49 + noise(v2*43)*.51;
        glint = .007;
        if (kind == 8) base = v.tint.rgb*(.25+fine*1.12+cloud*.39);
        if (kind == 9) base = v.tint.rgb*(.58+.59*fine+.21*cloud);
        if (kind == 10) base = v.tint.rgb*(.37+noise(float2(p.x+p.y,p.z)*float2(21,3))*.67+.59*fine);
        if (kind == 11) base = v.tint.rgb*(.53+.66*fine+.21*cloud);
    }
    if (settings.w > 24.5 && (kind == 5 || kind == 6)) {
        if (p.z < -.01) {
            float2 q = p.xy;
            float d = pathDistance(q,float2(0,-95),float2(0,0))*.76;
            float grain = noise(q*2.7)*.5 + noise(q*11)*.27 + noise(q*33)*.23;
            float damp = noise(q*.28);
            if (settings.w < 26.5) d = abs(q.y+8.8)*.74;
            else if (settings.w > 28.5 && settings.w < 29.5)
                d = min(d, pathDistance(q,float2(-5,-1),float2(5,-1))*.51);
            else if (settings.w > 30.5) {
                float track = abs(q.y - 1.15*sin(q.x*.115) - .17*sin(q.x*.39));
                float ruts = abs(track-.79);
                d = min(track*.82,.75+ruts);
                d = min(d, pathDistance(q,float2(-21,-1),float2(-21,9))*.75);
                d = min(d, pathDistance(q,float2(-21,-1),float2(-23,-19))*.88);
                d = min(d, pathDistance(q,float2(-3,0),float2(-3,10))*.71);
                d = min(d, pathDistance(q,float2(14,1),float2(14,6))*.79);
                d = min(d, pathDistance(q,float2(10,1),float2(12,-10)));
                d = min(d, pathDistance(q,float2(12,-10),float2(15,-55)));
                damp = damp*.58 + .42*noise(q*.083);
                grain = .78*grain + .22*noise(q*.46) - .18*(1-smoothstep(.04,.25,ruts));
            }
            else if (settings.w > 29.5) d = abs(q.x)*1.1;
            float grass = smoothstep(.49,2.1,d+grain-.5);
            float3 turf = lerp(float3(.21,.26,.115),float3(.39,.405,.21),damp);
            if (settings.w > 25.5 && settings.w < 26.5)
                turf *= 1+.17*sin(q.y*3+.4*sin(q.x*.62))*(1-smoothstep(5,8,abs(q.y)));
            base = lerp(float3(.43,.34,.235),turf,grass)*(.49+grain);
            if (kind == 6) base = lerp(float3(.64,.62,.56),float3(.88,.92,.95),grass)*(.87+.22*grain);
        }
    } else if (settings.w > 19.5 && (kind == 5 || kind == 6)) {
        bool river = settings.w < 21.5;
        if (river && kind == 6 && p.z < -.01) {
            base = float3(.66,.79,.87)*(.82+.21*noise(p.xy*.6));
        } else if ((river && p.z <= 1.141) || p.z < -.01) {
            float2 q = p.xy;
            float d = abs(q.y+4.3)*.65;
            if (settings.w > 23.5) d = min(d,abs(q.x-1.42)*.74);
            else if (settings.w > 22.5) d = min(abs(q.x)*.71,abs(q.y+8.8)*.72);
            else if (settings.w > 21.5) d = min(d,abs(q.x-1.3)*.68);
            else if (settings.w > 20.5) d = min(abs(q.y+4.42)*.81,abs(q.x+1.3));
            else d = abs(abs(q.y)-5.59)*.72;
            float grain = noise(q*2)*.57 + noise(q*9)*.3 + noise(q*35)*.13;
            float grass = smoothstep(.47,2.4,d+grain-.5);
            float3 turf = lerp(float3(.21,.26,.13),float3(.39,.405,.21),noise(q*.27));
            float3 earth = settings.w > 23.5 ? float3(.51,.32,.2) : float3(.44,.36,.27);
            base = lerp(earth,turf,grass)*(.49+grain);
            if (kind == 6) base = lerp(float3(.59,.57,.53),float3(.88,.92,.95),grass)*(.85+.26*grain);
            if (river) base = lerp(float3(.28,.225,.168)*(.46+grain),base,smoothstep(.35,1.14,p.z+.22*(grain-.5)));
        }
    } else if (settings.w > 10.5 && (kind == 5 || kind == 6)) {
        if (p.z < -.01) {
            float2 q = p.xy;
            float d = abs(q.x) + max(0.,q.y+2.);
            if (settings.w > 18.5) {
                d = min(pathDistance(q,float2(0,-90),float2(2,1))*.58,
                        pathDistance(q,float2(-17,4),float2(17,4))*.8);
                d = min(d,pathDistance(q,float2(-10,-12),float2(1,-12)));
            } else if (settings.w > 17.5) d = min(d,abs(q.y+5)*.84);
            else if (settings.w > 16.5) d = min(d*.68,abs(q.y+11)*.72);
            else if (settings.w > 15.5) d = min(d*.89,abs(q.y+9.4)*.79);
            else if (settings.w > 14.5) {
                d = abs(q.x)*.51 + max(0.,q.y-7.);
                d = min(d,abs(max(abs(q.x),abs(q.y))-6.5)*.63);
                d = min(d,abs(q.y+16.5)*.66);
            } else if (settings.w > 13.5) d = min(d*.77,abs(q.y+11.5)*.57);
            else if (settings.w > 12.5) {
                d = min(pathDistance(q,float2(0,-95),float2(0,-4)),pathDistance(q,float2(0,-4),float2(-1.25,-2)));
                d = min(d,pathDistance(q,float2(0,-4),float2(4.75,-.5)));
            } else if (settings.w < 11.5) d = min(d,pathDistance(q,float2(0,-13),float2(4.44,-10.8))*.75);
            float grain = noise(q*3)*.51 + noise(q*11)*.29 + noise(q*35)*.2;
            float damp = noise(q*.28);
            float path = smoothstep(.5,1.66,d+(grain-.5)*1.3+(damp-.5)*.8);
            float3 turf = lerp(float3(.21,.26,.13),float3(.39,.405,.21),damp);
            if (settings.w > 11.5 && settings.w < 12.5) turf *= float3(1.21,1.05,.94);
            base = lerp(float3(.44,.36,.27),turf,path)*(.55+.91*grain);
            if (kind == 6) base = lerp(float3(.58,.55,.49),float3(.88,.92,.95),path)*(.85+.26*grain);
        }
    } else if (settings.w > 6.5 && (kind == 5 || kind == 6)) {
        if (p.z < -.01 || (settings.w > 8.5 && p.z <= 1.141 && p.z >= 0)) {
            float grit = .6*noise(p.xy*1.57)+.4*noise(p.xy*12);
            float d = abs(p.x)*.66;
            if (settings.w > 9.5) d = abs(p.y)*.56;
            else if (settings.w > 8.5) d = pathDistance(p.xy,float2(-1,-55),float2(-1,-4))*.73;
            else if (settings.w > 7.5) d = min(pathDistance(p.xy,float2(0,-55),float2(0,-1))*.66,abs(p.y+6.6)*.59);
            else d = min(pathDistance(p.xy,float2(-1.5,-50),float2(-1.5,-1))*.81,abs(p.y+4)*.69);
            float3 turf = lerp(float3(.21,.26,.13),float3(.43,.42,.23),noise(p.xy*.28));
            float grass = smoothstep(.49,2,d+grit-.5);
            base = lerp(float3(.45,.36,.25),turf,grass)*(.49+grit);
            if (kind == 6) base = lerp(float3(.63,.61,.57),float3(.9,.94,.98),grass)*(.88+.21*grit);
            if (settings.w > 8.5 && p.z >= -.01) {
                float3 soil = lerp(float3(.21,.17,.13),float3(.44,.40,.32),grit);
                base = lerp(soil,base,smoothstep(.35,1.14,p.z+.22*(grit-.5)));
            }
            if (settings.w > 8.5 && p.z < -.01) base = float3(.66,.79,.87)*(.82+.21*noise(p.xy*.6));
        }
    } else if (settings.w > 8.5 && kind == 7) {
        float ripple = noise(p.xy*float2(7,1.3))*.75+noise(p.xy*float2(19,5))*.25;
        base = lerp(float3(.105,.21,.23),float3(.32,.44,.44),ripple);
        glint = .08;
    } else if (settings.w > 3.5 && (kind == 5 || kind == 6) && p.z < -.01) {
        base = estateGround(p.xy, kind == 6);
    } else if (settings.w > 2.5 && kind == 6 && p.z > 1.12 && p.z < 1.131) {
        base = float3(.84,.87,.89)*(.95+.1*noise(p.xy*3));
    } else if (settings.w > 2.5 && kind == 5 && p.z > -.01) {
        float d = min(pathDistance(p.xy,float2(-8,1),float2(8,1)),
                      pathDistance(p.xy,float2(2,1),float2(5,70)));
        d = min(d, pathDistance(p.xy,float2(-8,3.8),float2(.5,3.8)));
        float detail = noise(p.xy*1.2)*.55 + noise(p.xy*13)*.45;
        float3 bank = lerp(float3(.29,.30,.15),float3(.43,.39,.255),noise(p.xy*.34));
        base = lerp(float3(.42,.34,.23), bank, smoothstep(.5,3,d+detail-.7))*(.45+detail);
    } else if (settings.w > 2.5 && kind == 6 && p.z < -.01) {
        base *= float3(.75,.86,.92)*(.88+.17*noise(p.xy*.6));
    } else if (settings.w > 1.5 && (kind == 5 || kind == 6) && p.z < -.01)
        base = estateGround(p.xy, kind == 6);
    else if (settings.w > .5 && ((kind == 5 || kind == 6) && p.z < -.01))
        base = yardGround(p.xy, kind == 6);
    if (settings.z > .5 && kind != 5 && kind != 7) {
        base = v.tint.rgb;
        glint = 0;
    }
    float direct = saturate(dot(n,sun));
    float vis = visibility(p,n);
    float sky = skylight(p,n);
    float3 ambient = lerp(float3(.21,.19,.17),float3(.39,.45,.57),n.z*.5+.5);
    ambient *= .12 + .88*sky;
    float3 lighting = ambient + float3(1.38,1.13,.83)*direct*vis;
    float3 litColor = pow(max(base,0),2.2)*lighting;
    litColor += glint*pow(saturate(dot(n,normalize(sun+eye))),42)*vis*direct;
    float3 c = litColor*1.72;
    c = c/(1+.70*c);
    return float4(pow(saturate(c),1.0/2.2),1);
}
