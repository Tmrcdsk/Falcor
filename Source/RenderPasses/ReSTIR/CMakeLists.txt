add_plugin(ReSTIR)

target_sources(ReSTIR PRIVATE
    FinalShadingPass.cpp
    FinalShadingPass.h
    GBufferPass.cs.slang
    GBufferPass.cpp
    GBufferPass.h
    InitialCandidatePass.cs.slang
    InitialCandidatePass.cpp
    InitialCandidatePass.h
    ReSTIR.cpp
    SpatialResamplingPass.cpp
    SpatialResamplingPass.h
    TemporalResamplingPass.cpp
    TemporalResamplingPass.h
)

target_source_group(ReSTIR "RenderPasses")
