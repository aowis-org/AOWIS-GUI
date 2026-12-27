#pragma once
#include "drainage/rainfall_result_cells.h"
#include "drainage/rainfall_result_geometry.h"
#include "drainage/rainfall_simulation.h"
#include <QPointer>
#include <QCoreApplication>
#include <QTimer>
#include <functional>

// All requests share the existing Hydrology client. The widget serializes
// these optional reads with simulation and heatmap downloads.
class RainfallResultTools final : public QObject
{
public:
    using Metric = Rainfall::RasterMetric;
    enum class Work { Idle, Directions, Inspect };
    explicit RainfallResultTools(HydrologyServerClient *client) : client(client) {
        connect(client,&HydrologyServerClient::connectionReset,this,[this] { clear(); });
    }
    std::function<void()> changed;
    Work work() const { return active; }
    bool busy() const { return active != Work::Idle; }
    bool directionsReady() const { return complete; }
    const Rainfall::DepthGeometry &geometry() const { return grid; }
    const std::vector<std::uint8_t> &directions() const { return links; }
    std::optional<Rainfall::Cell> selected;
    std::optional<double> area, runoff, depth, original_elevation, conditioned_elevation;
    std::optional<std::uint8_t> downstream;
    QString error;
    bool inspected = false;
    int progress() const {
        return grid.valid() ? int(100.0*received/(double(grid.columns)*grid.rows)) : 0;
    }
    void clear() {
        cancel(); std::vector<std::uint8_t>().swap(links); complete=false; selected.reset(); inspected=false;
        area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); error.clear();
        grid={}; job.clear(); scenario.clear(); endpoint=QUrl(); received=0; notify();
    }
    void cancel() {
        if (!busy()) return;
        ++generation; client->cancelRasterWindow();
        if (active == Work::Directions) { std::vector<std::uint8_t>().swap(links); complete=false; }
        else { selected.reset(); area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); inspected=false; }
        active=Work::Idle; notify();
    }
    // A grid overlay needs no raster request. Bind the completed result even
    // when the user has not enabled arrows or inspection.
    void setResult(const RainfallSimulation::Result &result) {
        if (!busy() && configure(result)) notify();
    }
    void loadDirections(const RainfallSimulation::Result &result) {
        if (busy() || !configure(result) || complete) return;
        error.clear(); x=y=0; received=0;
        try { 
            if (std::size_t(grid.columns)>links.max_size()/std::size_t(grid.rows)) throw std::length_error("direction grid");
            links.resize(std::size_t(grid.columns)*grid.rows);
        } catch (const std::exception &) { fail(QCoreApplication::translate("RainfallResultTools","Direction raster allocation failed")); return; }
        active=Work::Directions; notify(); nextDirection();
    }
    bool inspect(const RainfallSimulation::Result &result, double lon, double lat) {
        if (busy() || !configure(result)) return false;
        selected=Rainfall::cellAt(grid,lon,lat);
        area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset(); inspected=false; error.clear();
        if (!selected) { error=QCoreApplication::translate("RainfallResultTools","Outside the result grid"); notify(); return false; }
        active=Work::Inspect; stage=0; notify(); nextInspection(); return true;
    }
private:
    HydrologyServerClient *client;
    Rainfall::DepthGeometry grid;
    Work active=Work::Idle;
    bool complete=false, depth_available=false;
    std::vector<std::uint8_t> links;
    QUrl endpoint;
    QString job,scenario;
    quint64 generation=0,received=0;
    int x=0,y=0,stage=0;
    void notify() { if (changed) changed(); }
    void fail(const QString &message) {
        if (active==Work::Directions) { std::vector<std::uint8_t>().swap(links); complete=false; }
        active=Work::Idle; error=message; notify();
    }
    bool configure(const RainfallSimulation::Result &r) {
        if (r.endpoint.isEmpty() || r.endpoint!=client->endpoint() || r.job_id.isEmpty() || r.scenario_id.isEmpty()) {
            fail(QCoreApplication::translate("RainfallResultTools","Result is unavailable on the active Hydrology server")); return false;
        }
        const auto geometry=Rainfall::nativeResultGeometry(r.terrain);
        if (!geometry) {
            fail(QCoreApplication::translate("RainfallResultTools","Invalid result grid")); return false;
        }
        const auto &g=*geometry;
        // The compact direction cache is tied to an immutable terrain job.
        // Never index it using the geometry of another result.
        if (job!=r.job_id || scenario!=r.scenario_id || endpoint!=r.endpoint ||
            grid.columns!=g.columns || grid.rows!=g.rows || grid.west!=g.west ||
            grid.north!=g.north || grid.step_lon!=g.step_lon || grid.step_lat!=g.step_lat ||
            grid.sample_centres!=g.sample_centres) {
            std::vector<std::uint8_t>().swap(links); complete=false; selected.reset();
            inspected=false; area.reset(); runoff.reset(); depth.reset(); original_elevation.reset(); conditioned_elevation.reset(); downstream.reset();
        }
        grid=g; job=r.job_id; scenario=r.scenario_id; endpoint=r.endpoint;
        depth_available=r.depthAvailable();
        return true;
    }
    void nextDirection() {
        if (active!=Work::Directions) return;
        const auto w=Rainfall::nextWindow(grid,x,y);
        const auto gen=generation; QPointer<RainfallResultTools> self(this);
        if (!client->requestRasterWindow(Metric::Downstream,job,scenario,w.x,w.y,w.width,w.height,
          [self,gen,w](HydrologyServerClient::RasterReply r) {
            if (!self || self->generation!=gen || self->active!=Work::Directions) return;
            if (!r.ok()) { self->fail(r.error); return; }
            for (int j=0;j<w.height;++j) for (int i=0;i<w.width;++i) {
                const auto d=Rainfall::direction(self->grid,{w.x+i,w.y+j},r.bytes.constData()+8*(j*w.width+i));
                if (!d) { self->fail(QCoreApplication::translate("RainfallResultTools","Invalid downstream link")); return; }
                self->links[std::size_t(w.y+j)*self->grid.columns+w.x+i]=*d;
            }
            self->received+=quint64(w.width)*w.height;
            self->x+=w.width;
            if (self->x==self->grid.columns) { self->x=0; self->y+=w.height; }
            if (self->y==self->grid.rows) { self->complete=true; self->active=Work::Idle; self->notify(); }
            else { self->notify(); QTimer::singleShot(0,self.data(),[self,gen] { if(self && self->generation==gen) self->nextDirection(); }); }
          })) fail(QCoreApplication::translate("RainfallResultTools","Could not request downstream raster"));
    }
    void nextInspection() {
        if (active!=Work::Inspect || !selected) return;
        if (stage==2 && !depth_available) ++stage;
        if (stage==3 && complete) {
            downstream=links[std::size_t(selected->y)*grid.columns+selected->x]; ++stage;
        }
        if (stage==6 || (stage==1 && area && *area==0)) {
            inspected=true; active=Work::Idle; notify(); return;
        }
        constexpr Metric metrics[]{Metric::ContributingArea,Metric::GeneratedRunoff,Metric::StandingDepth,
            Metric::Downstream,Metric::OriginalElevation,Metric::ConditionedElevation};
        const Metric metric=metrics[stage]; const auto cell=*selected;
        const auto gen=generation; QPointer<RainfallResultTools> self(this);
        if (!client->requestRasterWindow(metric,job,scenario,cell.x,cell.y,1,1,
          [self,gen,cell,metric](HydrologyServerClient::RasterReply r) {
            if (!self || self->generation!=gen || self->active!=Work::Inspect) return;
            if (!r.ok()) { self->fail(r.error); return; }
            if (metric==Metric::Downstream) {
                self->downstream=Rainfall::direction(self->grid,cell,r.bytes.constData());
                if (!self->downstream) { self->fail(QCoreApplication::translate("RainfallResultTools","Invalid downstream link")); return; }
            } else {
                const auto v=Rainfall::scalarSample(r.bytes.constData(),int(r.bytes.size()),Rainfall::isElevationMetric(metric));
                if (!v) { self->fail(QCoreApplication::translate("RainfallResultTools","Invalid result sample")); return; }
                if (metric==Metric::ContributingArea) self->area=v;
                else if (metric==Metric::GeneratedRunoff) self->runoff=v;
                else if (metric==Metric::OriginalElevation) self->original_elevation=v;
                else if (metric==Metric::ConditionedElevation) self->conditioned_elevation=v;
                else self->depth=v;
            }
            ++self->stage; self->nextInspection();
          })) fail(QCoreApplication::translate("RainfallResultTools","Could not request result cell"));
    }
};
